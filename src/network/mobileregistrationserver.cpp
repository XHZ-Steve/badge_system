#include "mobileregistrationserver.h"

#include <QHostAddress>
#include <QJsonDocument>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUdpSocket>
#include <QUuid>
#include <QtEndian>

namespace {
constexpr char kFrameMagic[4] = {'B', 'M', 'G', '2'};
constexpr auto kMobileDiscover = "BADGE_MOBILE_DISCOVER_V1";
constexpr auto kProofDiscover = "BADGE_PROOF_DISCOVER_V1";

bool isLanAddress(const QHostAddress &address)
{
    if (address.isLoopback()) return true;
    bool ok = false;
    const quint32 ip = address.toIPv4Address(&ok);
    if (!ok) {
        return address.protocol() == QAbstractSocket::IPv6Protocol && address.isLinkLocal();
    }
    return (ip & 0xff000000U) == 0x0a000000U
           || (ip & 0xfff00000U) == 0xac100000U
           || (ip & 0xffff0000U) == 0xc0a80000U
           || (ip & 0xffff0000U) == 0xa9fe0000U;
}

QJsonObject makeError(const QString &id, const QString &message)
{
    QJsonObject obj;
    if (!id.isEmpty()) obj.insert(QStringLiteral("id"), id);
    obj.insert(QStringLiteral("ok"), false);
    obj.insert(QStringLiteral("message"), message);
    return obj;
}
}

MobileRegistrationServer::MobileRegistrationServer(QObject *parent)
    : QObject(parent)
{
    m_tcp = new QTcpServer(this);
    m_tcp->setProxy(QNetworkProxy::NoProxy);
    m_discovery = new QUdpSocket(this);
    connect(m_tcp, &QTcpServer::newConnection, this, &MobileRegistrationServer::onNewConnection);
    connect(m_discovery, &QUdpSocket::readyRead, this, &MobileRegistrationServer::onDiscoveryReadyRead);
}

MobileRegistrationServer::~MobileRegistrationServer()
{
    stop();
}

void MobileRegistrationServer::setRequestHandler(RequestHandler handler)
{
    m_handler = std::move(handler);
}

bool MobileRegistrationServer::start(const QString &serverId, const QString &serverName, quint16 preferredPort)
{
    stop();
    m_serverId = serverId.trimmed().isEmpty()
        ? QUuid::createUuid().toString(QUuid::WithoutBraces)
        : serverId.trimmed();
    m_serverName = serverName.trimmed().isEmpty() ? QStringLiteral("管理端") : serverName.trimmed();

    if (!m_discovery->bind(QHostAddress::AnyIPv4, DiscoveryPort,
                           QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        m_lastError = QStringLiteral("手机发现端口 %1 无法监听：%2")
                          .arg(DiscoveryPort)
                          .arg(m_discovery->errorString());
        emit listeningChanged(false, 0, m_lastError);
        return false;
    }

    if (!m_tcp->listen(QHostAddress::AnyIPv4, preferredPort)
        && (preferredPort == 0 || !m_tcp->listen(QHostAddress::AnyIPv4, 0))) {
        m_lastError = QStringLiteral("手机登记端口无法监听：%1").arg(m_tcp->errorString());
        m_discovery->close();
        emit listeningChanged(false, 0, m_lastError);
        return false;
    }

    m_lastError.clear();
    emit listeningChanged(true, m_tcp->serverPort(),
                          QStringLiteral("手机登记监听中 :%1").arg(m_tcp->serverPort()));
    return true;
}

void MobileRegistrationServer::stop()
{
    if (m_tcp) m_tcp->close();
    if (m_discovery) m_discovery->close();
    const auto sockets = m_buffers.keys();
    for (QTcpSocket *socket : sockets) {
        if (socket) {
            socket->abort();
            socket->deleteLater();
        }
    }
    m_buffers.clear();
}

bool MobileRegistrationServer::isListening() const
{
    return m_tcp && m_tcp->isListening()
           && m_discovery && m_discovery->state() == QAbstractSocket::BoundState;
}

quint16 MobileRegistrationServer::tcpPort() const
{
    return m_tcp && m_tcp->isListening() ? m_tcp->serverPort() : 0;
}

void MobileRegistrationServer::onDiscoveryReadyRead()
{
    while (m_discovery->hasPendingDatagrams()) {
        QHostAddress sender;
        quint16 senderPort = 0;
        QByteArray request;
        request.resize(int(m_discovery->pendingDatagramSize()));
        m_discovery->readDatagram(request.data(), request.size(), &sender, &senderPort);
        const QByteArray trimmed = request.trimmed();
        if (!isLanAddress(sender) || !isListening()) continue;
        if (trimmed != kMobileDiscover && trimmed != kProofDiscover) continue;

        QJsonObject response{
            {QStringLiteral("type"), QStringLiteral("badge-mobile-server")},
            {QStringLiteral("version"), 2},
            {QStringLiteral("role"), QStringLiteral("master")},
            {QStringLiteral("id"), m_serverId},
            {QStringLiteral("name"), m_serverName},
            {QStringLiteral("tcp_port"), int(tcpPort())}
        };
        m_discovery->writeDatagram(QJsonDocument(response).toJson(QJsonDocument::Compact),
                                   sender, senderPort);
    }
}

void MobileRegistrationServer::onNewConnection()
{
    while (m_tcp->hasPendingConnections()) {
        QTcpSocket *socket = m_tcp->nextPendingConnection();
        if (!isLanAddress(socket->peerAddress())) {
            socket->disconnectFromHost();
            socket->deleteLater();
            continue;
        }
        if (m_buffers.size() >= MaxConnections) {
            sendFrame(socket, makeError(QString(), QStringLiteral("服务端繁忙，请稍后重试")));
            socket->disconnectFromHost();
            socket->deleteLater();
            continue;
        }
        m_buffers.insert(socket, {});
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] { onSocketReadyRead(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            m_buffers.remove(socket);
            socket->deleteLater();
        });
        if (socket->bytesAvailable() > 0) onSocketReadyRead(socket);
    }
}

void MobileRegistrationServer::onSocketReadyRead(QTcpSocket *socket)
{
    if (!m_buffers.contains(socket)) return;
    QByteArray &buffer = m_buffers[socket];
    buffer.append(socket->readAll());
    if (quint32(buffer.size()) > MaxFrameBytes + 8) {
        sendFrame(socket, makeError(QString(), QStringLiteral("请求数据包过大")));
        dropSocket(socket);
        return;
    }

    while (buffer.size() >= 8) {
        if (memcmp(buffer.constData(), kFrameMagic, 4) != 0) {
            sendFrame(socket, makeError(QString(), QStringLiteral("协议帧头无效")));
            dropSocket(socket);
            return;
        }
        const quint32 payloadLen = qFromBigEndian<quint32>(
            reinterpret_cast<const uchar *>(buffer.constData() + 4));
        if (payloadLen == 0 || payloadLen > MaxFrameBytes) {
            sendFrame(socket, makeError(QString(), QStringLiteral("请求长度无效")));
            dropSocket(socket);
            return;
        }
        if (buffer.size() < int(8 + payloadLen)) return;

        const QByteArray payload = buffer.mid(8, int(payloadLen));
        buffer.remove(0, int(8 + payloadLen));

        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(payload, &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
            sendFrame(socket, makeError(QString(), QStringLiteral("JSON 格式无效")));
            continue;
        }

        const QJsonObject req = doc.object();
        const QString reqId = req.value(QStringLiteral("id")).toString();
        const QString op = req.value(QStringLiteral("op")).toString();
        if (op == QStringLiteral("ping")) {
            sendFrame(socket, QJsonObject{
                {QStringLiteral("id"), reqId},
                {QStringLiteral("ok"), true},
                {QStringLiteral("name"), m_serverName}
            });
            continue;
        }

        if (!m_handler) {
            sendFrame(socket, makeError(reqId, QStringLiteral("登记服务未就绪")));
            continue;
        }

        QPointer<QTcpSocket> guarded(socket);
        m_handler(req, [this, guarded, reqId](QJsonObject resp) {
            if (!guarded || guarded->state() != QAbstractSocket::ConnectedState) return;
            if (!reqId.isEmpty() && !resp.contains(QStringLiteral("id"))) {
                resp.insert(QStringLiteral("id"), reqId);
            }
            sendFrame(guarded.data(), resp);
        });
    }
}

void MobileRegistrationServer::sendFrame(QTcpSocket *socket, const QJsonObject &payload)
{
    if (!socket || socket->state() != QAbstractSocket::ConnectedState) return;
    const QByteArray json = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    QByteArray frame(8 + json.size(), Qt::Uninitialized);
    memcpy(frame.data(), kFrameMagic, 4);
    qToBigEndian<quint32>(quint32(json.size()), reinterpret_cast<uchar *>(frame.data() + 4));
    memcpy(frame.data() + 8, json.constData(), json.size());
    socket->write(frame);
}

void MobileRegistrationServer::dropSocket(QTcpSocket *socket)
{
    m_buffers.remove(socket);
    if (socket) {
        socket->disconnectFromHost();
        socket->deleteLater();
    }
}
