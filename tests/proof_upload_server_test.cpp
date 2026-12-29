#include "proofuploadserver.h"

#include <QCoreApplication>
#include <QTemporaryDir>
#include <QUdpSocket>
#include <QTcpSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QImage>
#include <QBuffer>
#include <QFileInfo>
#include <QTimer>

#include <iostream>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    ProofUploadServer server;
    if (!directory.isValid() || !server.start(QStringLiteral("test-client"),
                                               QStringLiteral("测试登记端"), directory.path(),
                                               QStringLiteral("192.168.1.9"))) {
        std::cerr << "FAILED: server start\n";
        return 1;
    }

    QUdpSocket discovery;
    QTcpSocket upload;
    QByteArray response;
    bool receivedSignal = false;
    bool advertisedRegistrationUrl = false;
    QString receivedPath;
    QObject::connect(&server, &ProofUploadServer::proofReceived, &app,
                     [&](const QString &path, const QString &) {
        receivedSignal = true;
        receivedPath = path;
    });
    QObject::connect(&discovery, &QUdpSocket::readyRead, &app, [&] {
        while (discovery.hasPendingDatagrams()) {
            QByteArray datagram;
            QHostAddress sender;
            datagram.resize(int(discovery.pendingDatagramSize()));
            discovery.readDatagram(datagram.data(), datagram.size(), &sender);
            const QJsonObject found = QJsonDocument::fromJson(datagram).object();
            advertisedRegistrationUrl = advertisedRegistrationUrl
                || (found.value(QStringLiteral("master_host")).toString()
                        == QStringLiteral("192.168.1.9")
                    && found.value(QStringLiteral("mobile_port")).toInt() == 17896);
            const int port = found.value(QStringLiteral("port")).toInt();
            const QString token = found.value(QStringLiteral("token")).toString();
            if (port <= 0 || token.isEmpty()) continue;

            QImage image(32, 24, QImage::Format_RGB32);
            image.fill(Qt::green);
            QByteArray jpeg;
            QBuffer buffer(&jpeg);
            buffer.open(QIODevice::WriteOnly);
            image.save(&buffer, "JPG", 80);

            QObject::connect(&upload, &QTcpSocket::connected, &app, [&, token, jpeg] {
                QByteArray request = "POST /v1/proof HTTP/1.1\r\nHost: localhost\r\n";
                request += "X-Proof-Token: " + token.toUtf8() + "\r\n";
                request += "Content-Type: image/jpeg\r\nContent-Length: "
                           + QByteArray::number(jpeg.size()) + "\r\n\r\n" + jpeg;
                upload.write(request);
            });
            upload.connectToHost(QHostAddress::LocalHost, quint16(port));
        }
    });
    QObject::connect(&upload, &QTcpSocket::readyRead, &app, [&] { response += upload.readAll(); });
    QObject::connect(&upload, &QTcpSocket::disconnected, &app, [&] { app.quit(); });
    QTimer::singleShot(0, &app, [&] {
        const QByteArray request("BADGE_PROOF_DISCOVER_V1");
        discovery.writeDatagram(request, QHostAddress::LocalHost, 17893);
    });
    QTimer::singleShot(5000, &app, &QCoreApplication::quit);
    app.exec();

    const bool ok = advertisedRegistrationUrl && response.startsWith("HTTP/1.1 200") && receivedSignal
                    && QFileInfo::exists(receivedPath);
    if (!ok) {
        std::cerr << "FAILED: registration discovery/upload round trip\n" << response.constData() << '\n';
        return 1;
    }
    std::cout << "Registration discovery and proof upload round trip passed\n";
    return 0;
}
