#include "proofuploadserver.h"

#include <QTcpServer>
#include <QTcpSocket>
#include <QUdpSocket>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QImage>
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>

namespace {
constexpr auto kDiscoveryRequest = "BADGE_PROOF_DISCOVER_V1";

bool isLanAddress(const QHostAddress &address)
{
    if (address.isLoopback()) return true;
    const quint32 ip = address.toIPv4Address();
    if (ip == 0) return address.protocol() == QAbstractSocket::IPv6Protocol
                         && address.isLinkLocal();
    return (ip & 0xff000000U) == 0x0a000000U
           || (ip & 0xfff00000U) == 0xac100000U
           || (ip & 0xffff0000U) == 0xc0a80000U
           || (ip & 0xffff0000U) == 0xa9fe0000U;
}

QByteArray jsonError(const QString &message)
{
    return QJsonDocument(QJsonObject{{QStringLiteral("ok"), false},
                                     {QStringLiteral("error"), message}}).toJson(QJsonDocument::Compact);
}
}

ProofUploadServer::ProofUploadServer(QObject *parent) : QObject(parent)
{
    m_http = new QTcpServer(this);
    m_discovery = new QUdpSocket(this);
    connect(m_http, &QTcpServer::newConnection, this, &ProofUploadServer::onNewConnection);
    connect(m_discovery, &QUdpSocket::readyRead, this, &ProofUploadServer::onDiscoveryReadyRead);
}

ProofUploadServer::~ProofUploadServer()
{
    stop();
}

bool ProofUploadServer::start(const QString &clientId, const QString &clientName,
                              const QString &databaseDir, const QString &registrationUrl)
{
    stop();
    m_clientId = clientId.trimmed().isEmpty()
        ? QUuid::createUuid().toString(QUuid::WithoutBraces) : clientId.trimmed();
    m_clientName = clientName.trimmed().isEmpty() ? QStringLiteral("登记端") : clientName.trimmed();
    m_databaseDir = databaseDir;
    m_registrationUrl = registrationUrl.trimmed();
    m_token = QUuid::createUuid().toString(QUuid::WithoutBraces).remove('-');

    if (!m_discovery->bind(QHostAddress::AnyIPv4, DiscoveryPort,
                           QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        m_lastError = QStringLiteral("发现端口 %1 无法监听：%2")
                          .arg(DiscoveryPort).arg(m_discovery->errorString());
        emit listeningChanged(false, 0, m_lastError);
        return false;
    }
    if (!m_http->listen(QHostAddress::AnyIPv4, PreferredUploadPort)
        && !m_http->listen(QHostAddress::AnyIPv4, 0)) {
        m_lastError = QStringLiteral("照片上传端口无法监听：%1").arg(m_http->errorString());
        m_discovery->close();
        emit listeningChanged(false, 0, m_lastError);
        return false;
    }
    m_lastError.clear();
    emit listeningChanged(true, m_http->serverPort(),
                          QStringLiteral("手机证明上传监听中 :%1").arg(m_http->serverPort()));
    return true;
}

void ProofUploadServer::stop()
{
    if (m_http) m_http->close();
    if (m_discovery) m_discovery->close();
    const auto sockets = m_buffers.keys();
    for (QTcpSocket *socket : sockets) {
        socket->abort();
        socket->deleteLater();
    }
    m_buffers.clear();
    m_token.clear();
}

bool ProofUploadServer::isListening() const
{
    return m_http && m_http->isListening() && m_discovery && m_discovery->state() == QAbstractSocket::BoundState;
}

quint16 ProofUploadServer::uploadPort() const
{
    return m_http && m_http->isListening() ? m_http->serverPort() : 0;
}

void ProofUploadServer::onDiscoveryReadyRead()
{
    while (m_discovery->hasPendingDatagrams()) {
        QHostAddress sender;
        quint16 senderPort = 0;
        QByteArray request;
        request.resize(int(m_discovery->pendingDatagramSize()));
        m_discovery->readDatagram(request.data(), request.size(), &sender, &senderPort);
        if (!isLanAddress(sender) || request.trimmed() != kDiscoveryRequest || !isListening()) continue;
        QJsonObject response;
        response.insert(QStringLiteral("type"), QStringLiteral("badge-proof-listener"));
        response.insert(QStringLiteral("version"), 1);
        response.insert(QStringLiteral("id"), m_clientId);
        response.insert(QStringLiteral("name"), m_clientName);
        response.insert(QStringLiteral("port"), int(uploadPort()));
        response.insert(QStringLiteral("token"), m_token);
        response.insert(QStringLiteral("registration_url"), m_registrationUrl);
        m_discovery->writeDatagram(QJsonDocument(response).toJson(QJsonDocument::Compact),
                                   sender, senderPort);
    }
}

void ProofUploadServer::onNewConnection()
{
    while (m_http->hasPendingConnections()) {
        QTcpSocket *socket = m_http->nextPendingConnection();
        if (!isLanAddress(socket->peerAddress())) {
            socket->disconnectFromHost();
            socket->deleteLater();
            continue;
        }
        m_buffers.insert(socket, {});
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] { processSocket(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            m_buffers.remove(socket);
            socket->deleteLater();
        });
    }
}

void ProofUploadServer::processSocket(QTcpSocket *socket)
{
    QByteArray &request = m_buffers[socket];
    request += socket->readAll();
    if (request.size() > MaxRequestBytes) {
        sendResponse(socket, 413, jsonError(QStringLiteral("图片过大")));
        return;
    }
    const qsizetype headerEnd = request.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        if (request.size() > 16 * 1024)
            sendResponse(socket, 400, jsonError(QStringLiteral("请求头无效")));
        return;
    }
    const QList<QByteArray> lines = request.left(headerEnd).split('\n');
    if (lines.isEmpty()) { sendResponse(socket, 400, jsonError(QStringLiteral("请求无效"))); return; }
    const QList<QByteArray> first = lines.first().trimmed().split(' ');
    if (first.size() < 2) { sendResponse(socket, 400, jsonError(QStringLiteral("请求行无效"))); return; }
    QHash<QByteArray, QByteArray> headers;
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines.at(i).trimmed();
        const qsizetype colon = line.indexOf(':');
        if (colon > 0) headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
    }
    bool lengthOk = false;
    const qint64 contentLength = headers.value("content-length", "0").toLongLong(&lengthOk);
    if (!lengthOk || contentLength < 0 || contentLength > 600 * 1024) {
        sendResponse(socket, 413, jsonError(QStringLiteral("请求体过大或长度无效")));
        return;
    }
    const qsizetype bodyStart = headerEnd + 4;
    if (request.size() < bodyStart + contentLength) return;

    const QByteArray method = first.at(0);
    const QByteArray path = first.at(1);
    if (method == "GET" && path == "/v1/ping") {
        sendResponse(socket, 200, QJsonDocument(QJsonObject{
            {QStringLiteral("ok"), true}, {QStringLiteral("name"), m_clientName}
        }).toJson(QJsonDocument::Compact));
        return;
    }
    if (method != "POST" || path != "/v1/proof") {
        sendResponse(socket, 404, jsonError(QStringLiteral("接口不存在")));
        return;
    }
    if (QString::fromUtf8(headers.value("x-proof-token")) != m_token) {
        sendResponse(socket, 403, jsonError(QStringLiteral("连接令牌无效")));
        return;
    }
    QString imageError;
    const QByteArray normalized = normalizeImage(request.mid(bodyStart, contentLength), &imageError);
    if (normalized.isEmpty()) {
        sendResponse(socket, 400, jsonError(imageError));
        return;
    }
    QDir directory(m_databaseDir);
    if (!directory.mkpath(QStringLiteral(".proof-inbox"))) {
        sendResponse(socket, 500, jsonError(QStringLiteral("登记端无法创建收件目录")));
        return;
    }
    const QString target = directory.filePath(
        QStringLiteral(".proof-inbox/%1.jpg").arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));
    QFile file(target);
    if (!file.open(QIODevice::WriteOnly) || file.write(normalized) != normalized.size()) {
        sendResponse(socket, 500, jsonError(QStringLiteral("登记端无法保存图片")));
        return;
    }
    file.close();
    QString originalName = QString::fromUtf8(QByteArray::fromBase64(headers.value("x-proof-name-b64")));
    if (originalName.isEmpty()) originalName = QStringLiteral("手机证明照片.jpg");
    emit proofReceived(QDir::cleanPath(target), QFileInfo(originalName).fileName());
    sendResponse(socket, 200, QJsonDocument(QJsonObject{
        {QStringLiteral("ok"), true},
        {QStringLiteral("proof_id"), QFileInfo(target).baseName()},
        {QStringLiteral("file_name"), QFileInfo(target).fileName()}
    }).toJson(QJsonDocument::Compact));
}

void ProofUploadServer::sendResponse(QTcpSocket *socket, int status, const QByteArray &body,
                                     const QByteArray &contentType)
{
    const QByteArray phrase = status == 200 ? "OK" : status == 400 ? "Bad Request"
        : status == 403 ? "Forbidden" : status == 404 ? "Not Found"
        : status == 413 ? "Payload Too Large" : "Internal Server Error";
    QByteArray response = "HTTP/1.1 " + QByteArray::number(status) + ' ' + phrase + "\r\n";
    response += "Content-Type: " + contentType + "\r\n";
    response += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    response += "Connection: close\r\n\r\n";
    response += body;
    socket->write(response);
    socket->disconnectFromHost();
    m_buffers.remove(socket);
}

QByteArray ProofUploadServer::normalizeImage(const QByteArray &source, QString *error) const
{
    QImage image = QImage::fromData(source);
    if (image.isNull() || image.width() <= 0 || image.height() <= 0
        || qint64(image.width()) * image.height() > 40'000'000) {
        if (error) *error = QStringLiteral("文件不是有效图片或像素尺寸过大");
        return {};
    }
    if (image.width() > 1600 || image.height() > 1600)
        image = image.scaled(1600, 1600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    for (int quality : {82, 74, 66, 58, 50}) {
        QByteArray data;
        QBuffer buffer(&data);
        buffer.open(QIODevice::WriteOnly);
        if (image.save(&buffer, "JPG", quality) && data.size() <= 550 * 1024) return data;
    }
    if (error) *error = QStringLiteral("图片压缩后仍然过大");
    return {};
}
