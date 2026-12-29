#include "netserver.h"
#include "networkaddresses.h"
#include "taskproto.h"

#include <QDateTime>
#include <QHostAddress>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkProxy>
#include <QRandomGenerator>
#include <QUuid>
#include <algorithm>

namespace {
constexpr auto kMasterDiscoverProbe = "BADGE_MASTER_DISCOVER_V1";

bool isLanOrLoopback(const QHostAddress &address)
{
    if (address.isLoopback()) return true;
    bool ok = false;
    const quint32 ip = address.toIPv4Address(&ok);
    if (!ok) return false;
    return (ip & 0xff000000U) == 0x0a000000U
           || (ip & 0xfff00000U) == 0xac100000U
           || (ip & 0xffff0000U) == 0xc0a80000U
           || (ip & 0xffff0000U) == 0xa9fe0000U;
}

QString generateConfirmCode()
{
    const quint32 num = QRandomGenerator::global()->bounded(100000U, 1000000U);
    return QStringLiteral("%1-%2")
        .arg(num / 1000U, 3, 10, QLatin1Char('0'))
        .arg(num % 1000U, 3, 10, QLatin1Char('0'));
}
} // namespace

NetServer::NetServer(QObject *parent) : QObject(parent)
{
    m_pingTimer.setInterval(15000); // 15s 保活
    connect(&m_pingTimer, &QTimer::timeout, this, &NetServer::onPingTimer);
}

NetServer::~NetServer()
{
    stop();
}

bool NetServer::start(quint16 port, quint16 discoveryPort)
{
    stop();
    m_server = new QTcpServer(this);
    m_server->setProxy(QNetworkProxy::NoProxy);
    connect(m_server, &QTcpServer::newConnection, this, &NetServer::onNewConnection);
    if (!m_server->listen(QHostAddress::AnyIPv4, port)) {
        m_server->deleteLater();
        m_server = nullptr;
        return false;
    }
    if (discoveryPort > 0) {
        m_discovery = new QUdpSocket(this);
        if (m_discovery->bind(QHostAddress::AnyIPv4, discoveryPort,
                              QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
            connect(m_discovery, &QUdpSocket::readyRead,
                    this, &NetServer::onDiscoveryReadyRead);
        } else {
            m_discovery->deleteLater();
            m_discovery = nullptr;
        }
    }
    m_pingTimer.start();
    return true;
}

void NetServer::stop()
{
    m_pingTimer.stop();
    if (m_discovery) {
        m_discovery->close();
        m_discovery->deleteLater();
        m_discovery = nullptr;
    }
    if (m_server) {
        m_server->close();
        m_server->deleteLater();
        m_server = nullptr;
    }
    const auto pendingIds = m_pendingAuth.values();
    m_pendingAuth.clear();
    for (const PendingAuth &pending : pendingIds)
        emit slaveConfirmationCanceled(pending.pendingId);

    // 断开所有从机连接
    const auto sockets = m_ids.keys();
    for (QTcpSocket *s : sockets) {
        if (s) {
            s->abort();
            s->deleteLater();
        }
    }
    m_ids.clear();
    m_names.clear();
    m_connectedAt.clear();
    m_connectedAtStr.clear();
    m_lastSeen.clear();
    m_byId.clear();
}

bool NetServer::isListening() const
{
    return m_server && m_server->isListening();
}

void NetServer::setRequireClientConfirmation(bool required)
{
    m_requireConfirm = required;
}

void NetServer::approvePendingSlave(const QString &pendingId)
{
    if (pendingId.isEmpty()) return;
    for (auto it = m_pendingAuth.begin(); it != m_pendingAuth.end(); ++it) {
        if (it.value().pendingId == pendingId) {
            it.value().masterApproved = true;
            QTcpSocket *s = it.key();
            if (it.value().clientConfirmed)
                finalizePendingSlave(s);
            return;
        }
    }
}

void NetServer::rejectPendingSlave(const QString &pendingId, const QString &reason)
{
    if (pendingId.isEmpty()) return;
    QTcpSocket *target = nullptr;
    for (auto it = m_pendingAuth.constBegin(); it != m_pendingAuth.constEnd(); ++it) {
        if (it.value().pendingId == pendingId) {
            target = it.key();
            break;
        }
    }
    if (!target) return;
    m_pendingAuth.remove(target);
    const QString msg = reason.trimmed().isEmpty()
        ? QStringLiteral("管理端已拒绝连接")
        : reason.trimmed();
    sendTo(target, TaskProto::makeAuthRejected(msg));
    target->flush();
    emit slaveConfirmationCanceled(pendingId);
    dropSocket(target);
}

void NetServer::onDiscoveryReadyRead()
{
    while (m_discovery && m_discovery->hasPendingDatagrams()) {
        QHostAddress sender;
        quint16 senderPort = 0;
        QByteArray request;
        request.resize(int(m_discovery->pendingDatagramSize()));
        m_discovery->readDatagram(request.data(), request.size(), &sender, &senderPort);
        if (!isListening() || !isLanOrLoopback(sender)) continue;
        if (request.trimmed() != kMasterDiscoverProbe) continue;

        QJsonArray ips;
        for (const QString &ip : localIpv4Addresses())
            ips.append(ip);
        const QJsonObject reply{
            {QStringLiteral("type"), QStringLiteral("badge-master-announce")},
            {QStringLiteral("proto"), TaskProto::PROTO_VERSION},
            {QStringLiteral("name"), QHostInfo::localHostName()},
            {QStringLiteral("port"), int(m_server->serverPort())},
            {QStringLiteral("require_confirm"), m_requireConfirm},
            {QStringLiteral("ips"), ips},
        };
        m_discovery->writeDatagram(QJsonDocument(reply).toJson(QJsonDocument::Compact),
                                   sender, senderPort);
    }
}

QStringList NetServer::connectedSlaveNames() const
{
    QStringList out;
    for (auto it = m_names.constBegin(); it != m_names.constEnd(); ++it)
        if (!m_ids.value(it.key()).isEmpty())
            out << it.value();
    return out;
}

QVector<NetServer::ConnectedSlave> NetServer::connectedSlaves() const
{
    QVector<ConnectedSlave> out;
    for (auto it = m_byId.constBegin(); it != m_byId.constEnd(); ++it) {
        QTcpSocket *s = it.value();
        if (!s || it.key().isEmpty()) continue;
        ConnectedSlave info;
        info.slaveId = it.key();
        info.slaveName = m_names.value(s);
        info.peer = s->peerAddress().toString();
        info.connectedAt = m_connectedAtStr.value(s);
        out.append(info);
    }
    std::sort(out.begin(), out.end(), [](const ConnectedSlave &a, const ConnectedSlave &b) {
        if (a.connectedAt != b.connectedAt) return a.connectedAt < b.connectedAt;
        return a.slaveName < b.slaveName;
    });
    return out;
}

bool NetServer::kickSlave(const QString &slaveId, const QString &reason)
{
    QTcpSocket *s = m_byId.value(slaveId, nullptr);
    if (!s) return false;
    const QString msg = reason.trimmed().isEmpty()
        ? QStringLiteral("已被管理端移出连接")
        : reason.trimmed();
    sendTo(s, TaskProto::makeAuthRejected(msg));
    s->flush();

    disconnect(s, nullptr, this, nullptr);
    m_pendingAuth.remove(s);
    m_ids.remove(s);
    m_names.remove(s);
    m_connectedAt.remove(s);
    m_connectedAtStr.remove(s);
    m_lastSeen.remove(s);
    m_byId.remove(slaveId);
    emit slaveDisconnected(slaveId);

    // 优雅关闭连接以确保客户端读到 auth_rejected 并停止自动重连
    connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
    s->disconnectFromHost();
    QPointer<QTcpSocket> guard(s);
    QTimer::singleShot(1500, s, [guard] {
        if (guard) {
            guard->abort();
            guard->deleteLater();
        }
    });
    return true;
}

QString NetServer::slaveName(const QString &slaveId) const
{
    QTcpSocket *s = m_byId.value(slaveId, nullptr);
    return s ? m_names.value(s, QString()) : QString();
}

bool NetServer::pushToSlave(const QString &slaveId, const QJsonObject &msg)
{
    QTcpSocket *s = m_byId.value(slaveId, nullptr);
    if (!s || s->state() != QAbstractSocket::ConnectedState) return false;
    sendTo(s, msg);
    return true;
}

void NetServer::broadcast(const QJsonObject &msg)
{
    const auto sockets = m_byId.values();
    for (QTcpSocket *socket : sockets)
        sendTo(socket, msg);
}

void NetServer::onNewConnection()
{
    while (QTcpSocket *s = m_server->nextPendingConnection()) {
        m_ids.insert(s, QString());
        m_connectedAt.insert(s, QDateTime::currentSecsSinceEpoch());
        m_lastSeen.insert(s, QDateTime::currentSecsSinceEpoch());
        connect(s, &QTcpSocket::readyRead, this, &NetServer::onReadyRead);
        connect(s, &QTcpSocket::disconnected, this, &NetServer::onSocketDisconnected);
        if (s->state() != QAbstractSocket::ConnectedState) {
            dropSocket(s);
            continue;
        }
        if (s->bytesAvailable() > 0) readPendingFrames(s);
    }
}

void NetServer::onReadyRead()
{
    auto *s = qobject_cast<QTcpSocket*>(sender());
    if (s) readPendingFrames(s);
}

void NetServer::readPendingFrames(QTcpSocket *s)
{
    if (!m_ids.contains(s)) return;
    m_lastSeen.insert(s, QDateTime::currentSecsSinceEpoch());
    while (s->canReadLine()) {
        QByteArray line = s->readLine();
        if (line.size() > TaskProto::MAX_FRAME_BYTES) { dropSocket(s); return; }
        handleLine(s, line);
        if (!m_ids.contains(s)) return;
    }
    // 与客户端一样限制“尚未收到换行符”的半帧, 防止缓冲无限增长。
    if (s->bytesAvailable() > TaskProto::MAX_FRAME_BYTES)
        dropSocket(s);
}

void NetServer::handleLine(QTcpSocket *s, const QByteArray &line)
{
    QJsonObject msg = TaskProto::decode(line);
    if (msg.isEmpty()) return;
    TaskProto::Type type = TaskProto::messageType(msg);

    if (type == TaskProto::Type::Ping) { // 保活
        m_lastSeen.insert(s, QDateTime::currentSecsSinceEpoch());
        sendTo(s, TaskProto::makePong(msg.value(QStringLiteral("t")).toInteger()));
        return;
    }

    if (type == TaskProto::Type::Hello) {
        QString id = msg.value(QStringLiteral("slave_id")).toString();
        if (id.isEmpty())
            id = QStringLiteral("slave-%1").arg(quintptr(s), 0, 16);
        QString name = msg.value(QStringLiteral("slave_name")).toString();
        if (name.isEmpty()) name = id.left(13);

        const QString registeredId = m_ids.value(s);
        if (!registeredId.isEmpty()) {
            if (registeredId == id) {
                sendTo(s, TaskProto::makeWelcome(TaskProto::PROTO_VERSION, TaskProto::nowString()));
                s->flush();
            }
            return;
        }

        if (m_requireConfirm) {
            if (m_pendingAuth.contains(s)) {
                sendTo(s, TaskProto::makeAuthPending(m_pendingAuth.value(s).code,
                                                     QHostInfo::localHostName()));
                s->flush();
                return;
            }
            PendingAuth pending;
            pending.pendingId = QUuid::createUuid().toString(QUuid::WithoutBraces);
            pending.slaveId = id;
            pending.slaveName = name;
            pending.code = generateConfirmCode();
            pending.createdAt = QDateTime::currentSecsSinceEpoch();
            m_pendingAuth.insert(s, pending);
            sendTo(s, TaskProto::makeAuthPending(pending.code, QHostInfo::localHostName()));
            s->flush();
            emit slaveConfirmationRequested(pending.pendingId, id, name,
                                            s->peerAddress().toString(), pending.code);
            return;
        }

        // 同一 slaveId 旧连接仍在线: 顶掉旧连接
        QTcpSocket *old = m_byId.value(id, nullptr);
        if (old && old != s) dropSocket(old);

        // 跨连接类型哈希重登记
        m_ids.insert(s, id);
        m_names.insert(s, name);
        m_connectedAtStr.insert(s, TaskProto::nowString());
        m_byId.insert(id, s);
        sendTo(s, TaskProto::makeWelcome(TaskProto::PROTO_VERSION,
                                         TaskProto::nowString()));
        s->flush();
        emit slaveConnected(id, name, s->peerAddress().toString());
        return;
    }

    if (type == TaskProto::Type::AuthConfirm && m_pendingAuth.contains(s)) {
        PendingAuth &pending = m_pendingAuth[s];
        const QString code = msg.value(QStringLiteral("code")).toString().trimmed();
        if (code != pending.code) return;
        pending.clientConfirmed = true;
        emit slaveConfirmationStateChanged(pending.pendingId, true);
        if (pending.masterApproved)
            finalizePendingSlave(s);
        return;
    }

    // 未注册连接只接受 hello / auth_confirm
    QString id = m_ids.value(s);
    if (id.isEmpty()) return;
    if (type == TaskProto::Type::Pong) { // 仅刷新保活
        m_lastSeen.insert(s, QDateTime::currentSecsSinceEpoch());
        return;
    }
    emit messageReceived(id, msg);
}

void NetServer::finalizePendingSlave(QTcpSocket *s)
{
    if (!s || !m_pendingAuth.contains(s)) return;
    const PendingAuth pending = m_pendingAuth.take(s);
    QTcpSocket *old = m_byId.value(pending.slaveId, nullptr);
    if (old && old != s) dropSocket(old);

    m_ids.insert(s, pending.slaveId);
    m_names.insert(s, pending.slaveName);
    m_connectedAtStr.insert(s, TaskProto::nowString());
    m_byId.insert(pending.slaveId, s);
    sendTo(s, TaskProto::makeWelcome(TaskProto::PROTO_VERSION,
                                     TaskProto::nowString()));
    s->flush();
    emit slaveConfirmationCanceled(pending.pendingId);
    emit slaveConnected(pending.slaveId, pending.slaveName, s->peerAddress().toString());
}

void NetServer::onSocketDisconnected()
{
    auto *s = qobject_cast<QTcpSocket*>(sender());
    if (!s) return;
    const QString pendingId = m_pendingAuth.contains(s)
        ? m_pendingAuth.take(s).pendingId : QString();
    QString id = m_ids.value(s);
    m_ids.remove(s);
    m_names.remove(s);
    m_connectedAt.remove(s);
    m_connectedAtStr.remove(s);
    m_lastSeen.remove(s);
    if (!pendingId.isEmpty())
        emit slaveConfirmationCanceled(pendingId);
    if (!id.isEmpty() && m_byId.value(id) == s) {
        m_byId.remove(id);
        emit slaveDisconnected(id);
    }
    s->deleteLater();
}

void NetServer::onPingTimer()
{
    qint64 now = QDateTime::currentSecsSinceEpoch();
    const auto sockets = m_ids.keys();
    for (QTcpSocket *s : sockets) {
        if (!s) continue;
        if (m_pendingAuth.contains(s)) {
            const PendingAuth pending = m_pendingAuth.value(s);
            if (now - pending.createdAt > 65) {
                rejectPendingSlave(pending.pendingId, QStringLiteral("连接确认超时，已断开"));
            }
            continue;
        }
        bool registered = !m_ids.value(s).isEmpty();
        qint64 born = m_connectedAt.value(s, now);
        qint64 seen = m_lastSeen.value(s, now);
        // 未注册 10s 踢除 / 已注册 45s 无任何流量断开 (从机随即自动重连)
        if ((!registered && now - born > 10) || (now - seen > 45)) {
            dropSocket(s);
            continue;
        }
        if (s->state() == QAbstractSocket::ConnectedState)
            sendTo(s, TaskProto::makePing(now));
    }
}

void NetServer::dropSocket(QTcpSocket *s)
{
    if (!s) return;
    const QString pendingId = m_pendingAuth.contains(s)
        ? m_pendingAuth.take(s).pendingId : QString();
    QString id = m_ids.value(s);
    m_ids.remove(s);
    m_names.remove(s);
    m_connectedAt.remove(s);
    m_connectedAtStr.remove(s);
    m_lastSeen.remove(s);
    if (!pendingId.isEmpty())
        emit slaveConfirmationCanceled(pendingId);
    if (!id.isEmpty() && m_byId.value(id) == s) {
        m_byId.remove(id);
        emit slaveDisconnected(id);
    }
    s->abort();
    s->deleteLater();
}

void NetServer::sendTo(QTcpSocket *s, const QJsonObject &msg)
{
    if (!s || s->state() != QAbstractSocket::ConnectedState) return;
    QByteArray ba = TaskProto::encode(msg);
    if (!ba.isEmpty()) s->write(ba);
}
