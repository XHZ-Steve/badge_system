#ifndef PROOFUPLOADSERVER_H
#define PROOFUPLOADSERVER_H

#include <QObject>
#include <QHash>
#include <QString>

class QTcpServer;
class QTcpSocket;
class QUdpSocket;

// 登记端的轻量局域网“无线相机”接收器。
// UDP 负责自动发现，HTTP 原始图片请求负责上传；不依赖网页或云服务。
class ProofUploadServer final : public QObject
{
    Q_OBJECT
public:
    explicit ProofUploadServer(QObject *parent = nullptr);
    ~ProofUploadServer() override;

    bool start(const QString &clientId, const QString &clientName, const QString &databaseDir,
               const QString &registrationUrl = QString());
    void stop();
    bool isListening() const;
    quint16 uploadPort() const;
    QString lastError() const { return m_lastError; }

signals:
    void proofReceived(const QString &path, const QString &originalName);
    void listeningChanged(bool listening, quint16 port, const QString &message);

private:
    void onDiscoveryReadyRead();
    void onNewConnection();
    void processSocket(QTcpSocket *socket);
    void sendResponse(QTcpSocket *socket, int status, const QByteArray &body,
                      const QByteArray &contentType = "application/json; charset=utf-8");
    QByteArray normalizeImage(const QByteArray &source, QString *error) const;

    static constexpr quint16 DiscoveryPort = 17893;
    static constexpr quint16 PreferredUploadPort = 17892;
    static constexpr qsizetype MaxRequestBytes = 700 * 1024;

    QTcpServer *m_http = nullptr;
    QUdpSocket *m_discovery = nullptr;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    QString m_clientId;
    QString m_clientName;
    QString m_databaseDir;
    QString m_registrationUrl;
    QString m_token;
    QString m_lastError;
};

#endif
