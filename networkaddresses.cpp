#include "networkaddresses.h"

#include <QAbstractSocket>
#include <QNetworkInterface>
#include <QRegularExpression>

QStringList localIpv4Addresses()
{
    QStringList physical, other, linkLocal;
    for (const auto &ifc : QNetworkInterface::allInterfaces()) {
        if (!ifc.flags().testFlag(QNetworkInterface::IsUp) ||
            !ifc.flags().testFlag(QNetworkInterface::IsRunning) ||
            ifc.flags().testFlag(QNetworkInterface::IsLoopBack))
            continue;
        if (ifc.type() == QNetworkInterface::Virtual || ifc.type() == QNetworkInterface::Ppp)
            continue;
        for (const auto &e : ifc.addressEntries()) {
            if (e.ip().protocol() != QAbstractSocket::IPv4Protocol || e.ip().isLoopback()) continue;
            const auto ip = e.ip().toIPv4Address();
            // 198.18.0.0/15 常用于代理虚拟网卡，不能作为对端的局域网地址。
            if ((ip & 0xFFFE0000u) == 0xC6120000u || ip == 0) continue;
            if (e.ip().isLinkLocal())
                linkLocal << e.ip().toString();
            else if (ifc.type() == QNetworkInterface::Wifi || ifc.type() == QNetworkInterface::Ethernet)
                physical << e.ip().toString();
            else
                other << e.ip().toString();
        }
    }
    QStringList ips = physical.isEmpty() ? other : physical;
    if (ips.isEmpty()) ips = linkLocal;
    ips.removeDuplicates();
    return ips;
}

QStringList localRegistrationEndpoints(quint16 port)
{
    QStringList addresses = localIpv4Addresses();
    for (auto &address : addresses)
        address += QLatin1Char(':') + QString::number(port);
    return addresses;
}

bool parseRegistrationEndpoint(const QString &input, QString &host, int &port)
{
    static const QRegularExpression endpoint(QStringLiteral("^([A-Za-z0-9][A-Za-z0-9.-]*)(?::([0-9]{1,5}))?$"));
    const auto match = endpoint.match(input.trimmed());
    if (!match.hasMatch()) return false;
    const int selected = match.captured(2).isEmpty() ? port : match.captured(2).toInt();
    if (selected < 1024 || selected > 65535) return false;
    host = match.captured(1);
    port = selected;
    return true;
}
