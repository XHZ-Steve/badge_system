#include "netserver.h"
#include "taskproto.h"

#include <QDateTime>
#include <QNetworkProxy>

NetServer::NetServer(QObject *parent) : QObject(parent)
{
    m_pingTimer.setInterval(15000); // 15s 保活
    connect(&m_pingTimer, &QTimer::timeout, this, &NetServer::onPingTimer);
}

NetServer::~NetServer()
{
    stop();
}

bool NetServer::start(quint16 port)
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
    m_pingTimer.start();
    return true;
}

void NetServer::stop()
{
    m_pingTimer.stop();
    if (m_server) {
        m_server->close();
        m_server->deleteLater();
        m_server = nullptr;
    }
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
    m_lastSeen.clear();
    m_byId.clear();
}

bool NetServer::isListening() const
{
    return m_server && m_server->isListening();
}

QStringList NetServer::connectedSlaveNames() const
{
    QStringList out;
    for (auto it = m_names.constBegin(); it != m_names.constEnd(); ++it)
        if (!m_ids.value(it.key()).isEmpty())
            out << it.value();
    return out;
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

        // 同一 slaveId 旧连接仍在线: 顶掉旧连接
        QTcpSocket *old = m_byId.value(id, nullptr);
        if (old && old != s) dropSocket(old);

        // 跨连接类型哈希重登记
        m_ids.insert(s, id);
        m_names.insert(s, name);
        m_byId.insert(id, s);
        sendTo(s, TaskProto::makeWelcome(TaskProto::PROTO_VERSION,
                                         TaskProto::nowString()));
        s->flush();
        emit slaveConnected(id, name, s->peerAddress().toString());
        return;
    }

    // 未注册连接只接受 hello
    QString id = m_ids.value(s);
    if (id.isEmpty()) return;
    if (type == TaskProto::Type::Pong) { // 仅刷新保活
        m_lastSeen.insert(s, QDateTime::currentSecsSinceEpoch());
        return;
    }
    emit messageReceived(id, msg);
}

void NetServer::onSocketDisconnected()
{
    auto *s = qobject_cast<QTcpSocket*>(sender());
    if (!s) return;
    QString id = m_ids.value(s);
    m_ids.remove(s);
    m_names.remove(s);
    m_connectedAt.remove(s);
    m_lastSeen.remove(s);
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
    QString id = m_ids.value(s);
    m_ids.remove(s);
    m_names.remove(s);
    m_connectedAt.remove(s);
    m_lastSeen.remove(s);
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
