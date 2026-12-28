#include "netclient.h"

#include <QAbstractSocket>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <algorithm>

namespace {
constexpr auto kMasterDiscoverProbe = "BADGE_MASTER_DISCOVER_V1";
constexpr qint64 kMasterExpireMs = 10000;

// 指数退避序列(秒): 2,4,8,15,30 封顶循环
const int kBackoffSecs[] = {2, 4, 8, 15, 30};
constexpr int kBackoffCount = 5;

// 判断 host 是否为本机的某个 IPv4 地址; 若是, 返回 127.0.0.1 以绕过
// Windows 防火墙对本机 LAN IP 回环(hairpin)连接的拦截, 否则原样返回.
QString normalizeLocalHost(const QString &host)
{
    QString h = host.trimmed();
    if (h.isEmpty() || h == QStringLiteral("127.0.0.1") || h.compare(QStringLiteral("localhost"), Qt::CaseInsensitive) == 0)
        return h;
    const auto ifaces = QNetworkInterface::allInterfaces();
    for (const auto &ifc : ifaces) {
        if (!ifc.flags().testFlag(QNetworkInterface::IsUp) ||
            !ifc.flags().testFlag(QNetworkInterface::IsRunning))
            continue;
        for (const auto &e : ifc.addressEntries()) {
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && e.ip().toString() == h)
                return QStringLiteral("127.0.0.1");
        }
    }
    return h;
}
} // namespace

MasterDiscoveryClient::MasterDiscoveryClient(QObject *parent) : QObject(parent)
{
    connect(&m_timer, &QTimer::timeout, this, &MasterDiscoveryClient::probeNow);
}

MasterDiscoveryClient::~MasterDiscoveryClient()
{
    stop();
}

void MasterDiscoveryClient::setDiscoveryPort(quint16 port)
{
    m_discoveryPort = port;
}

void MasterDiscoveryClient::start(int intervalMs)
{
    if (!m_socket) {
        m_socket = new QUdpSocket(this);
        m_socket->setProxy(QNetworkProxy::NoProxy);
        if (m_socket->bind(QHostAddress::AnyIPv4, 0,
                           QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
            connect(m_socket, &QUdpSocket::readyRead,
                    this, &MasterDiscoveryClient::onReadyRead);
        } else {
            m_socket->deleteLater();
            m_socket = nullptr;
            return;
        }
    }
    m_timer.start(qMax(500, intervalMs));
    probeNow();
}

void MasterDiscoveryClient::stop()
{
    m_timer.stop();
    if (m_socket) {
        m_socket->close();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
}

void MasterDiscoveryClient::probeNow()
{
    pruneExpired();
    if (!m_socket || m_discoveryPort == 0) return;
    const QByteArray probe(kMasterDiscoverProbe);
    m_socket->writeDatagram(probe, QHostAddress::Broadcast, m_discoveryPort);
    m_socket->writeDatagram(probe, QHostAddress::LocalHost, m_discoveryPort);
    const auto ifaces = QNetworkInterface::allInterfaces();
    for (const auto &ifc : ifaces) {
        if (!ifc.flags().testFlag(QNetworkInterface::IsUp)
            || !ifc.flags().testFlag(QNetworkInterface::IsRunning)
            || ifc.flags().testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const auto &entry : ifc.addressEntries()) {
            const QHostAddress bc = entry.broadcast();
            if (bc.protocol() == QAbstractSocket::IPv4Protocol && !bc.isNull())
                m_socket->writeDatagram(probe, bc, m_discoveryPort);
        }
    }
}

void MasterDiscoveryClient::onReadyRead()
{
    bool changed = false;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    while (m_socket && m_socket->hasPendingDatagrams()) {
        QHostAddress sender;
        quint16 senderPort = 0;
        QByteArray datagram;
        datagram.resize(int(m_socket->pendingDatagramSize()));
        m_socket->readDatagram(datagram.data(), datagram.size(), &sender, &senderPort);

        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(datagram, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) continue;
        const QJsonObject obj = doc.object();
        if (obj.value(QStringLiteral("type")).toString() != QStringLiteral("badge-master-announce"))
            continue;
        const int port = obj.value(QStringLiteral("port")).toInt();
        if (port < 1 || port > 65535) continue;

        QString host;
        if (!sender.isLoopback() && sender.protocol() == QAbstractSocket::IPv4Protocol) {
            host = sender.toString();
        } else {
            const QJsonArray ips = obj.value(QStringLiteral("ips")).toArray();
            if (!ips.isEmpty()) host = ips.first().toString().trimmed();
            if (host.isEmpty()) host = QStringLiteral("127.0.0.1");
        }
        const QString name = obj.value(QStringLiteral("name")).toString().trimmed();
        const bool requireConfirm = obj.value(QStringLiteral("require_confirm")).toBool(false);

        DiscoveredMaster entry;
        entry.host = host;
        entry.port = quint16(port);
        entry.name = name.isEmpty() ? host : name;
        entry.requireConfirm = requireConfirm;
        entry.lastSeenMs = nowMs;

        const QString ep = entry.endpoint();
        bool found = false;
        for (DiscoveredMaster &existing : m_masters) {
            if (existing.endpoint() == ep) {
                if (existing.name != entry.name || existing.requireConfirm != entry.requireConfirm)
                    changed = true;
                existing = entry;
                found = true;
                break;
            }
        }
        if (!found) {
            m_masters.append(entry);
            changed = true;
        }
    }
    if (changed) {
        std::sort(m_masters.begin(), m_masters.end(),
                  [](const DiscoveredMaster &a, const DiscoveredMaster &b) {
                      return a.endpoint() < b.endpoint();
                  });
    }
    const int before = m_masters.size();
    pruneExpired();
    if (m_masters.size() != before) changed = false; // pruneExpired already emitted
    if (changed)
        emit mastersChanged(m_masters);
}

void MasterDiscoveryClient::pruneExpired()
{
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const int before = m_masters.size();
    m_masters.erase(std::remove_if(m_masters.begin(), m_masters.end(),
                                   [nowMs](const DiscoveredMaster &m) {
                                       return nowMs - m.lastSeenMs > kMasterExpireMs;
                                   }),
                    m_masters.end());
    if (m_masters.size() != before)
        emit mastersChanged(m_masters);
}

NetClient::NetClient(QObject *parent) : QObject(parent)
{
    m_reconnectTimer.setSingleShot(true);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &NetClient::tryReconnect);
    m_sock = new QTcpSocket(this);
    m_sock->setProxy(QNetworkProxy::NoProxy);
    m_handshakeTimer.setSingleShot(true);
    m_helloRetryTimer.setInterval(1200);
    connect(&m_helloRetryTimer, &QTimer::timeout, this, &NetClient::sendHello);
    connect(&m_handshakeTimer, &QTimer::timeout, this, [this] {
        const bool connected = m_sock->state() == QAbstractSocket::ConnectedState;
        m_helloRetryTimer.stop();
        m_restarting = true;
        m_sock->abort();
        m_restarting = false;
        if (!m_userStopped) scheduleReconnect();
        setStateText(connected ? QStringLiteral("%1:%2 未完成握手，请核对登记端连接地址").arg(m_host).arg(m_port)
                               : QStringLiteral("连接超时，请检查同网连接及管理端防火墙"));
    });
    connect(m_sock, &QTcpSocket::connected, this, &NetClient::onConnected);
    connect(m_sock, &QTcpSocket::readyRead, this, &NetClient::onReadyRead);
    connect(m_sock, &QTcpSocket::disconnected, this, &NetClient::onDisconnected);
    connect(m_sock, QOverload<QAbstractSocket::SocketError>::of(&QAbstractSocket::errorOccurred),
            this, &NetClient::onErrorOccurred);
}

NetClient::~NetClient()
{
    m_userStopped = true;
    m_reconnectTimer.stop();
    m_handshakeTimer.stop();
    m_helloRetryTimer.stop();
    if (m_sock) m_sock->abort();
}

void NetClient::setServer(const QString &host, quint16 port)
{
    m_host = host.trimmed();
    m_port = port;
}

void NetClient::setIdentity(const QString &slaveId, const QString &slaveName)
{
    m_slaveId = slaveId;
    m_slaveName = slaveName;
}

bool NetClient::isReady() const
{
    return m_sock && m_sock->state() == QAbstractSocket::ConnectedState && m_welcomed;
}

bool NetClient::isConnecting() const
{
    return m_awaitingConfirm
           || (m_sock && (m_sock->state() == QAbstractSocket::ConnectingState
                          || m_sock->state() == QAbstractSocket::HostLookupState
                          || (m_sock->state() == QAbstractSocket::ConnectedState && !m_welcomed)));
}

void NetClient::connectToServer()
{
    startConnection(true);
}

void NetClient::startConnection(bool resetBackoff)
{
    if (m_host.isEmpty() || m_port == 0) {
        setStateText(QStringLiteral("未配置管理端 IP"));
        return;
    }
    m_userStopped = false;
    if (resetBackoff)
        m_backoffIdx = 0;      // 只有用户主动连接时重置; 自动重连必须保留退避进度
    m_reconnectTimer.stop();
    m_handshakeTimer.stop();
    m_helloRetryTimer.stop();
    if (m_awaitingConfirm) {
        m_awaitingConfirm = false;
        m_pendingConfirmCode.clear();
        emit confirmationCleared();
    }
    m_restarting = true;
    m_sock->abort();
    m_restarting = false;
    // 若目标 IP 是本机地址, 自动改用 127.0.0.1 连接(绕过 Windows 防火墙对本机 LAN IP 回环的拦截)
    const QString realHost = normalizeLocalHost(m_host);
    setStateText(QStringLiteral("连接中 %1:%2 ...").arg(m_host).arg(m_port));
    m_handshakeTimer.start(6000);
    m_sock->connectToHost(realHost, m_port);
}

void NetClient::disconnectFromServer()
{
    m_userStopped = true;
    m_reconnectTimer.stop();
    m_handshakeTimer.stop();
    m_helloRetryTimer.stop();
    if (m_sock->state() != QAbstractSocket::UnconnectedState)
        m_sock->abort();
    m_welcomed = false;
    if (m_awaitingConfirm) {
        m_awaitingConfirm = false;
        m_pendingConfirmCode.clear();
        emit confirmationCleared();
    }
    setStateText(QStringLiteral("未连接"));
}

void NetClient::confirmConnection(const QString &code)
{
    if (!m_awaitingConfirm || !m_sock || m_sock->state() != QAbstractSocket::ConnectedState)
        return;
    const QString clean = code.trimmed().isEmpty() ? m_pendingConfirmCode : code.trimmed();
    sendLine(TaskProto::makeAuthConfirm(clean));
    m_sock->flush();
    setStateText(QStringLiteral("已确认识别码，等待管理端允许…"));
}

void NetClient::onConnected()
{
    m_welcomed = false;
    m_handshakeTimer.start(6000);
    sendHello();
    m_helloRetryTimer.start();
    setStateText(QStringLiteral("正在与管理端握手…"));
    if (m_sock->bytesAvailable() > 0) onReadyRead();
}

void NetClient::sendHello()
{
    if (m_welcomed || m_sock->state() != QAbstractSocket::ConnectedState) return;
    const QString id = m_slaveId.isEmpty() ? QStringLiteral("slave") : m_slaveId;
    const QString name = m_slaveName.isEmpty() ? id.left(13) : m_slaveName;
    sendLine(TaskProto::makeHello(id, name, TaskProto::PROTO_VERSION));
    m_sock->flush();
}

void NetClient::onReadyRead()
{
    while (m_sock->canReadLine()) {
        QByteArray line = m_sock->readLine();
        if (line.size() > TaskProto::MAX_FRAME_BYTES) {
            m_sock->abort();
            return;
        }
        QJsonObject msg = TaskProto::decode(line);
        if (msg.isEmpty()) continue;
        TaskProto::Type type = TaskProto::messageType(msg);
        if (type == TaskProto::Type::Ping) { // 主机保活, 直接回 pong
            sendLine(TaskProto::makePong(msg.value(QStringLiteral("t")).toInteger()));
            continue;
        }
        if (type == TaskProto::Type::AuthPending) {
            m_helloRetryTimer.stop();
            m_handshakeTimer.start(65000);
            m_awaitingConfirm = true;
            m_pendingConfirmCode = msg.value(QStringLiteral("code")).toString().trimmed();
            const QString masterName = msg.value(QStringLiteral("master_name")).toString().trimmed();
            setStateText(QStringLiteral("等待双端核对识别码 %1…").arg(m_pendingConfirmCode));
            emit confirmationRequired(m_pendingConfirmCode, masterName);
            continue;
        }
        if (type == TaskProto::Type::AuthRejected) {
            const QString reason = msg.value(QStringLiteral("reason")).toString().trimmed();
            const QString text = reason.isEmpty() ? QStringLiteral("管理端已拒绝连接") : reason;
            m_userStopped = true;
            m_reconnectTimer.stop();
            m_handshakeTimer.stop();
            m_helloRetryTimer.stop();
            if (m_awaitingConfirm) {
                m_awaitingConfirm = false;
                m_pendingConfirmCode.clear();
                emit confirmationCleared();
            }
            m_restarting = true;
            m_sock->abort();
            m_restarting = false;
            setStateText(text);
            emit confirmationRejected(text);
            return;
        }
        if (type == TaskProto::Type::Welcome) {
            if (m_welcomed) continue;
            m_handshakeTimer.stop();
            m_helloRetryTimer.stop();
            if (m_awaitingConfirm) {
                m_awaitingConfirm = false;
                m_pendingConfirmCode.clear();
                emit confirmationCleared();
            }
            m_welcomed = true;
            m_backoffIdx = 0;
            setStateText(QStringLiteral("已连接管理端 %1:%2").arg(m_host).arg(m_port));
            emit readyChanged(true);
            emit messageReceived(msg); // 上层据此发起 get_classes + sync_request
            continue;
        }
        if (m_welcomed) emit messageReceived(msg);
    }
    // 攻击者或异常对端若一直不发换行符, canReadLine() 永远为 false。
    // 必须对未完成帧也限长, 否则 QTcpSocket 缓冲会无上限增长。
    if (m_sock->bytesAvailable() > TaskProto::MAX_FRAME_BYTES)
        m_sock->abort();
}

void NetClient::onDisconnected()
{
    m_handshakeTimer.stop();
    m_helloRetryTimer.stop();
    const bool was = m_welcomed;
    m_welcomed = false;
    if (m_awaitingConfirm) {
        m_awaitingConfirm = false;
        m_pendingConfirmCode.clear();
        emit confirmationCleared();
    }
    if (was) emit readyChanged(false);
    if (!m_userStopped && !m_restarting) {
        if (!m_reconnectTimer.isActive()) {
            scheduleReconnect();
            setStateText(QStringLiteral("连接断开，正在等待重连"));
        }
    }
}

void NetClient::onErrorOccurred(QAbstractSocket::SocketError err)
{
    if (m_userStopped || m_restarting || m_sock->state() != QAbstractSocket::UnconnectedState) return;
    m_handshakeTimer.stop();
    m_helloRetryTimer.stop();
    if (!m_reconnectTimer.isActive()) scheduleReconnect();
    if (err == QAbstractSocket::ConnectionRefusedError)
        setStateText(QStringLiteral("连接被拒绝，请确认管理端正在监听此端口"));
    else if (err == QAbstractSocket::HostNotFoundError)
        setStateText(QStringLiteral("找不到管理端，请检查地址"));
    else
        setStateText(QStringLiteral("连接失败：%1").arg(m_sock->errorString()));
}

void NetClient::tryReconnect()
{
    if (m_userStopped) return;
    if (m_sock->state() == QAbstractSocket::ConnectedState
        || m_sock->state() == QAbstractSocket::ConnectingState)
        return;
    startConnection(false);
}

void NetClient::scheduleReconnect()
{
    const int secs = kBackoffSecs[qMin(m_backoffIdx, kBackoffCount - 1)];
    m_backoffIdx = qMin(m_backoffIdx + 1, kBackoffCount - 1);
    m_reconnectTimer.start(secs * 1000);
}

void NetClient::sendGetClasses(int reqId, const QString &department)
{
    sendLine(TaskProto::makeGetClasses(reqId, department));
}

void NetClient::sendGetDepartments(int reqId)
{
    sendLine(TaskProto::makeGetDepartments(reqId));
}

void NetClient::sendSearchStudents(int reqId, const QString &keyword,
                                   const QString &className, int limit,
                                   const QString &department)
{
    sendLine(TaskProto::makeSearchStudents(reqId, keyword, className, limit, department));
}

void NetClient::sendSubmitTask(const TaskProto::PrintTask &t)
{
    sendLine(TaskProto::makeSubmitTask(t));
}

void NetClient::sendSyncRequest(const QVector<QPair<QString, QString>> &tasks)
{
    sendLine(TaskProto::makeSyncRequest(tasks));
}

bool NetClient::requestFaceMatch(const QString &request, const QByteArray &jpeg)
{
    if (!isReady() || jpeg.isEmpty() || jpeg.size() > TaskProto::MAX_FACE_JPEG_BYTES) return false;
    sendLine({{QStringLiteral("type"), TaskProto::typeId(TaskProto::Type::FaceMatch)},
              {QStringLiteral("request"), request},
              {QStringLiteral("jpeg"), QString::fromLatin1(jpeg.toBase64())}});
    return true;
}

void NetClient::sendLine(const QJsonObject &msg)
{
    // 注意: 这里只能检查 TCP 连接状态, 不能用 isReady()(它要求已收到 welcome)。
    // 否则 hello 握手消息会被"需要先 welcome"的条件挡住, 形成死锁:
    // hello 发不出去 → 主机收不到 hello → 永远不回 welcome → 连接永远不 ready。
    if (!m_sock || m_sock->state() != QAbstractSocket::ConnectedState) return;
    QByteArray ba = TaskProto::encode(msg);
    if (!ba.isEmpty()) m_sock->write(ba);
}

void NetClient::setStateText(const QString &t)
{
    if (t == m_lastState) return;
    m_lastState = t;
    emit stateChanged(t);
}
