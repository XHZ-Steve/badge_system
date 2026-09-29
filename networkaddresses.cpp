#include "networkaddresses.h"

#include <QAbstractSocket>
#include <QNetworkInterface>

// 本机局域网 IPv4 地址汇总 (联网后自动获取)
QStringList localIpv4Addresses()
{
    QStringList ips;
    const auto ifaces = QNetworkInterface::allInterfaces();
    for (const auto &ifc : ifaces) {
        if (!ifc.flags().testFlag(QNetworkInterface::IsUp) ||
            !ifc.flags().testFlag(QNetworkInterface::IsRunning) ||
            ifc.flags().testFlag(QNetworkInterface::IsLoopBack))
            continue;
        for (const auto &e : ifc.addressEntries()) {
            if (e.ip().protocol() == QAbstractSocket::IPv4Protocol)
                ips << e.ip().toString();
        }
    }
    return ips;
}
