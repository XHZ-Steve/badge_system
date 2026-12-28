#ifndef NETCLIENT_H
#define NETCLIENT_H

#include <QObject>
#include <QTcpSocket>
#include <QUdpSocket>
#include <QTimer>
#include <QJsonObject>
#include <QVector>
#include <QPair>
#include <QString>
#include "taskproto.h"

struct DiscoveredMaster {
    QString host;
    quint16 port = 0;
    QString name;
    bool requireConfirm = false;
    qint64 lastSeenMs = 0;
    QString endpoint() const { return QStringLiteral("%1:%2").arg(host).arg(port); }
};

class MasterDiscoveryClient : public QObject
{
    Q_OBJECT
public:
    explicit MasterDiscoveryClient(QObject *parent = nullptr);
    ~MasterDiscoveryClient() override;

    void setDiscoveryPort(quint16 port = 17894);
    void start(int intervalMs = 3000);
    void stop();
    void probeNow();
    QVector<DiscoveredMaster> masters() const { return m_masters; }

signals:
    void mastersChanged(const QVector<DiscoveredMaster> &masters);

private:
    void onReadyRead();
    void pruneExpired();

    QUdpSocket *m_socket = nullptr;
    QTimer m_timer;
    quint16 m_discoveryPort = 17894;
    QVector<DiscoveredMaster> m_masters;
};

// 从机端 TCP 客户端: 连接主机, 指数退避自动重连, 支持双端识别码二次确认, 收发行分隔 JSON 报文
class NetClient : public QObject
{
    Q_OBJECT
public:
    explicit NetClient(QObject *parent = nullptr);
    ~NetClient() override;

    void setServer(const QString &host, quint16 port);
    void setIdentity(const QString &slaveId, const QString &slaveName); // hello 报文身份
    void connectToServer();        // 立即连接 (自动重连也走这里)
    void disconnectFromServer();   // 手动断开 (停止自动重连)
    void confirmConnection(const QString &code); // 确认识别码一致
    bool isReady() const;          // 已连接且已收到 welcome
    bool isConnecting() const;
    bool isReconnectScheduled() const { return m_reconnectTimer.isActive(); }
    QString host() const { return m_host; }
    quint16 port() const { return m_port; }

    void sendGetClasses(int reqId, const QString &department = QString());
    void sendGetDepartments(int reqId);
    void sendSearchStudents(int reqId, const QString &keyword,
                            const QString &className, int limit,
                            const QString &department = QString());
    void sendSubmitTask(const TaskProto::PrintTask &t);
    void sendSyncRequest(const QVector<QPair<QString, QString>> &tasks); // {task_key, status}
    bool requestFaceMatch(const QString &request, const QByteArray &jpeg);

signals:
    void readyChanged(bool up);                 // welcome 后 true / 断开 false
    void messageReceived(const QJsonObject &msg);
    void stateChanged(const QString &text);     // 连接状态人话描述 (状态指示用)
    void confirmationRequired(const QString &code, const QString &masterName);
    void confirmationRejected(const QString &reason);
    void confirmationCleared();

private slots:
    void onConnected();
    void onReadyRead();
    void onDisconnected();
    void onErrorOccurred(QAbstractSocket::SocketError err);
    void tryReconnect();

private:
    void startConnection(bool resetBackoff);
    void sendHello();
    void sendLine(const QJsonObject &msg);
    void scheduleReconnect();
    void setStateText(const QString &t);

    QTcpSocket *m_sock = nullptr;
    QString m_host;
    quint16 m_port = 0;
    QString m_slaveId;
    QString m_slaveName;
    QTimer m_reconnectTimer;
    QTimer m_handshakeTimer;
    QTimer m_helloRetryTimer;
    int m_backoffIdx = 0;
    bool m_userStopped = false;
    bool m_welcomed = false;
    bool m_awaitingConfirm = false;
    QString m_pendingConfirmCode;
    bool m_restarting = false;
    QString m_lastState;
};

#endif
