#ifndef NETSERVER_H
#define NETSERVER_H

#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUdpSocket>
#include <QHash>
#include <QMap>
#include <QTimer>
#include <QJsonObject>
#include <QPointer>

// 主机端 TCP 服务: 监听端口, 管理从机连接, 支持 UDP 局域网发现与双端识别码二次确认
class NetServer : public QObject
{
    Q_OBJECT
public:
    static constexpr quint16 DiscoveryPort = 17894;

    explicit NetServer(QObject *parent = nullptr);
    ~NetServer() override;

    bool start(quint16 port, quint16 discoveryPort = DiscoveryPort);
    void stop();
    bool isListening() const;

    void setRequireClientConfirmation(bool required);
    bool requireClientConfirmation() const { return m_requireConfirm; }
    void approvePendingSlave(const QString &pendingId);
    void rejectPendingSlave(const QString &pendingId, const QString &reason = QString());

    struct ConnectedSlave {
        QString slaveId;
        QString slaveName;
        QString peer;
        QString connectedAt;
    };

    QStringList connectedSlaveNames() const;
    QVector<ConnectedSlave> connectedSlaves() const;
    QString slaveName(const QString &slaveId) const;  // 显示名, 未知返回空
    bool kickSlave(const QString &slaveId, const QString &reason = QString());
    bool pushToSlave(const QString &slaveId, const QJsonObject &msg); // 未在线返回 false
    QPointer<QTcpSocket> slaveConnection(const QString &slaveId) const { return m_byId.value(slaveId); }
    void broadcast(const QJsonObject &msg);

signals:
    void slaveConnected(const QString &slaveId, const QString &slaveName, const QString &peer);
    void slaveDisconnected(const QString &slaveId);
    void messageReceived(const QString &slaveId, const QJsonObject &msg);
    void slaveConfirmationRequested(const QString &pendingId, const QString &slaveId,
                                    const QString &slaveName, const QString &peer,
                                    const QString &code);
    void slaveConfirmationStateChanged(const QString &pendingId, bool clientConfirmed);
    void slaveConfirmationCanceled(const QString &pendingId);

private slots:
    void onNewConnection();
    void onReadyRead();
    void onSocketDisconnected();
    void onPingTimer();
    void onDiscoveryReadyRead();

private:
    struct PendingAuth {
        QString pendingId;
        QString slaveId;
        QString slaveName;
        QString code;
        bool masterApproved = false;
        bool clientConfirmed = false;
        qint64 createdAt = 0;
    };

    void handleLine(QTcpSocket *s, const QByteArray &line);
    void readPendingFrames(QTcpSocket *s);
    void finalizePendingSlave(QTcpSocket *s);
    void sendTo(QTcpSocket *s, const QJsonObject &msg);
    void dropSocket(QTcpSocket *s);

    QTcpServer *m_server = nullptr;
    QUdpSocket *m_discovery = nullptr;
    bool m_requireConfirm = false;
    QHash<QTcpSocket*, PendingAuth> m_pendingAuth;
    QHash<QTcpSocket*, QString> m_ids;        // 已注册 slaveId (未发 hello 为空)
    QHash<QTcpSocket*, QString> m_names;
    QHash<QTcpSocket*, qint64> m_connectedAt; // 未注册超时踢除用
    QHash<QTcpSocket*, QString> m_connectedAtStr; // 显示用接入时间
    QHash<QTcpSocket*, qint64> m_lastSeen;    // 保活判定
    QMap<QString, QTcpSocket*> m_byId;        // slaveId -> socket
    QTimer m_pingTimer;
};

#endif
