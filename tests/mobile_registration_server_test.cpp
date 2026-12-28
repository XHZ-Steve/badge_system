#include "mobileregistrationserver.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpSocket>
#include <QUdpSocket>
#include <QtEndian>
#include <cstdlib>

namespace {
void check(bool cond, const char *msg)
{
    if (!cond) {
        qFatal("Test assertion failed: %s", msg);
    }
}

QByteArray makeFrame(const QJsonObject &obj)
{
    const QByteArray json = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    QByteArray frame(8 + json.size(), Qt::Uninitialized);
    memcpy(frame.data(), "BMG2", 4);
    qToBigEndian<quint32>(quint32(json.size()), reinterpret_cast<uchar *>(frame.data() + 4));
    memcpy(frame.data() + 8, json.constData(), json.size());
    return frame;
}

QJsonObject readFrame(QTcpSocket &socket)
{
    QElapsedTimer timer;
    timer.start();
    while (socket.bytesAvailable() < 8 && timer.elapsed() < 3000) {
        QCoreApplication::processEvents();
        socket.waitForReadyRead(50);
    }
    const QByteArray header = socket.read(8);
    check(header.size() == 8 && memcmp(header.constData(), "BMG2", 4) == 0, "valid BMG2 header");
    const quint32 len = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(header.constData() + 4));
    while (socket.bytesAvailable() < int(len) && timer.elapsed() < 3000) {
        QCoreApplication::processEvents();
        socket.waitForReadyRead(50);
    }
    return QJsonDocument::fromJson(socket.read(int(len))).object();
}
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    MobileRegistrationServer server;
    server.setRequestHandler([](const QJsonObject &req, MobileRegistrationServer::Responder respond) {
        const QString op = req.value(QStringLiteral("op")).toString();
        if (op == QStringLiteral("get_config")) {
            respond(QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("test"), 42}});
        } else {
            respond(QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("message"), QStringLiteral("unknown")}});
        }
    });
    check(server.start(QStringLiteral("master-1"), QStringLiteral("测试管理端"), 0), "server.start");
    check(server.isListening(), "server.isListening");
    check(server.tcpPort() > 0, "server.tcpPort > 0");

    QUdpSocket udp;
    check(udp.bind(QHostAddress::LocalHost, 0), "udp.bind");
    const QByteArray probe("BADGE_MOBILE_DISCOVER_V1");
    check(udp.writeDatagram(probe, QHostAddress::LocalHost, MobileRegistrationServer::DiscoveryPort) == probe.size(),
          "udp.writeDatagram");
    QElapsedTimer discTimer;
    discTimer.start();
    while (!udp.hasPendingDatagrams() && discTimer.elapsed() < 2000) {
        QCoreApplication::processEvents();
        udp.waitForReadyRead(50);
    }
    check(udp.hasPendingDatagrams(), "udp.hasPendingDatagrams");
    QByteArray datagram;
    datagram.resize(int(udp.pendingDatagramSize()));
    udp.readDatagram(datagram.data(), datagram.size());
    const QJsonObject disc = QJsonDocument::fromJson(datagram).object();
    check(disc.value(QStringLiteral("type")).toString() == QStringLiteral("badge-mobile-server"), "disc type");
    check(disc.value(QStringLiteral("tcp_port")).toInt() == int(server.tcpPort()), "disc tcp_port");

    QTcpSocket tcp;
    tcp.connectToHost(QHostAddress::LocalHost, server.tcpPort());
    QElapsedTimer connTimer;
    connTimer.start();
    while (tcp.state() != QAbstractSocket::ConnectedState && connTimer.elapsed() < 2000) {
        QCoreApplication::processEvents();
        tcp.waitForConnected(50);
    }
    check(tcp.state() == QAbstractSocket::ConnectedState, "tcp.waitForConnected");

    tcp.write(makeFrame(QJsonObject{{QStringLiteral("id"), QStringLiteral("1")}, {QStringLiteral("op"), QStringLiteral("ping")}}));
    tcp.flush();
    const QJsonObject pong = readFrame(tcp);
    check(pong.value(QStringLiteral("ok")).toBool(), "pong ok");
    check(pong.value(QStringLiteral("id")).toString() == QStringLiteral("1"), "pong id");
    check(pong.value(QStringLiteral("name")).toString() == QStringLiteral("测试管理端"), "pong name");

    tcp.write(makeFrame(QJsonObject{{QStringLiteral("id"), QStringLiteral("2")}, {QStringLiteral("op"), QStringLiteral("get_config")}}));
    tcp.flush();
    const QJsonObject cfg = readFrame(tcp);
    check(cfg.value(QStringLiteral("ok")).toBool(), "cfg ok");
    check(cfg.value(QStringLiteral("id")).toString() == QStringLiteral("2"), "cfg id");
    check(cfg.value(QStringLiteral("test")).toInt() == 42, "cfg test");

    return 0;
}
