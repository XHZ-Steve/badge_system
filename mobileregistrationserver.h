#ifndef MOBILEREGISTRATIONSERVER_H
#define MOBILEREGISTRATIONSERVER_H

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <functional>

class QTcpServer;
class QTcpSocket;
class QUdpSocket;

// 非 HTTP 局域网手机登记服务：
// UDP 17893 负责局域网自动发现，TCP 17896 使用 BMG2 二进制长度前缀 JSON 帧传输。
class MobileRegistrationServer final : public QObject
{
    Q_OBJECT
public:
    using Responder = std::function<void(const QJsonObject &)>;
    using RequestHandler = std::function<void(const QJsonObject &request, Responder respond)>;

    explicit MobileRegistrationServer(QObject *parent = nullptr);
    ~MobileRegistrationServer() override;

    void setRequestHandler(RequestHandler handler);
    bool start(const QString &serverId, const QString &serverName, quint16 preferredPort = PreferredTcpPort);
    void stop();
    bool isListening() const;
    quint16 tcpPort() const;
    QString lastError() const { return m_lastError; }

    static constexpr quint16 DiscoveryPort = 17893;
    static constexpr quint16 PreferredTcpPort = 17896;

signals:
    void listeningChanged(bool listening, quint16 port, const QString &message);

private:
    void onDiscoveryReadyRead();
    void onNewConnection();
    void onSocketReadyRead(QTcpSocket *socket);
    void sendFrame(QTcpSocket *socket, const QJsonObject &payload);
    void dropSocket(QTcpSocket *socket);

    static constexpr quint32 MaxFrameBytes = 2 * 1024 * 1024;
    static constexpr int MaxConnections = 16;

    QTcpServer *m_tcp = nullptr;
    QUdpSocket *m_discovery = nullptr;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    RequestHandler m_handler;
    QString m_serverId;
    QString m_serverName;
    QString m_lastError;
};

#endif
