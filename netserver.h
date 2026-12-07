#ifndef NETSERVER_H
#define NETSERVER_H

#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QHash>
#include <QMap>
#include <QTimer>
#include <QJsonObject>
#include <QPointer>

// 主机端 TCP 服务: 监听端口, 管理从机连接, 收发行分隔 JSON 报文
class NetServer : public QObject
{
    Q_OBJECT
public:
    explicit NetServer(QObject *parent = nullptr);
    ~NetServer() override;

    bool start(quint16 port);
    void stop();
    bool isListening() const;

    QStringList connectedSlaveNames() const;
    QString slaveName(const QString &slaveId) const;  // 显示名, 未知返回空
    bool pushToSlave(const QString &slaveId, const QJsonObject &msg); // 未在线返回 false
    QPointer<QTcpSocket> slaveConnection(const QString &slaveId) const { return m_byId.value(slaveId); }
    void broadcast(const QJsonObject &msg);

signals:
    void slaveConnected(const QString &slaveId, const QString &slaveName, const QString &peer);
    void slaveDisconnected(const QString &slaveId);
    void messageReceived(const QString &slaveId, const QJsonObject &msg);

private slots:
    void onNewConnection();
    void onReadyRead();
    void onSocketDisconnected();
    void onPingTimer();

private:
    void handleLine(QTcpSocket *s, const QByteArray &line);
    void readPendingFrames(QTcpSocket *s);
    void sendTo(QTcpSocket *s, const QJsonObject &msg);
    void dropSocket(QTcpSocket *s);

    QTcpServer *m_server = nullptr;
    QHash<QTcpSocket*, QString> m_ids;        // 已注册 slaveId (未发 hello 为空)
    QHash<QTcpSocket*, QString> m_names;
    QHash<QTcpSocket*, qint64> m_connectedAt; // 未注册超时踢除用
    QHash<QTcpSocket*, qint64> m_lastSeen;    // 保活判定
    QMap<QString, QTcpSocket*> m_byId;        // slaveId -> socket
    QTimer m_pingTimer;
};

#endif
