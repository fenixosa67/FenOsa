// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QList>
#include <QString>

// An IPv6 address counts with and without brackets.
bool IsIpAddress(const QString &text);
bool IsIpAddressV6(const QString &text);

// Takes the brackets off in place.
QString UnwrapIPV6Host(QString &host);
// IPv6 in brackets, anything else as it is.
QString WrapIPV6Host(const QString &host);

QString DisplayAddress(const QString &host, int port); // empty for no host and port 0
// "1.2.3.4:443 (example.com)", without the name when it says nothing new.
QString DisplayDest(const QString &destination, const QString &domain);

constexpr bool IsValidPort(int port) {
    return port > 0 && port <= 65535;
}

// A TCP port nobody uses now, 0 when there is none. Give the address you will listen on: with IPv6 switched off Windows
// refuses the address that means every interface.
int MkPort(const QString &address = {});
// All different.
QList<int> MkManyPorts(int count, const QString &address = QStringLiteral("127.0.0.1"));
