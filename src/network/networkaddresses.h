#pragma once

#include <QStringList>

QStringList localIpv4Addresses();
QStringList localRegistrationEndpoints(quint16 port);
bool parseRegistrationEndpoint(const QString &input, QString &host, int &port);
