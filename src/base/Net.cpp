// FenOsa · 2026-12-22 · GPL-3.0
#include "include/base/Net.h"

#include <QHostAddress>
#include <QTcpServer>

#include <memory>
#include <vector>

#include "include/base/UserLog.h"

using namespace Qt::StringLiterals;

namespace {
    QAbstractSocket::NetworkLayerProtocol protocolOf(const QString &text) {
        return QHostAddress(text).protocol();
    }

    bool listenAnywhere(QTcpServer &server) {
        return server.listen(QHostAddress::Any) || server.listen(QHostAddress::AnyIPv4);
    }

    // The port stays taken for as long as the server lives.
    std::unique_ptr<QTcpServer> takePort(const QString &address) {
        auto server = std::make_unique<QTcpServer>();
        const QHostAddress host(address);
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (host.isNull() ? listenAnywhere(*server) : server->listen(host)) return server;
        }
        LogForUser(u"[Ports] no free local port on %1: %2"_s.arg(host.isNull() ? u"any interface"_s : address, server->errorString()));
        return server;
    }
}

bool IsIpAddressV6(const QString &text) {
    QString bare = text;
    if (bare.startsWith(u'[')) bare.removeFirst();
    if (bare.endsWith(u']')) bare.chop(1);
    return protocolOf(bare) == QAbstractSocket::IPv6Protocol;
}

bool IsIpAddress(const QString &text) {
    return protocolOf(text) == QAbstractSocket::IPv4Protocol || IsIpAddressV6(text);
}

QString UnwrapIPV6Host(QString &host) {
    return host.remove(u'[').remove(u']');
}

QString WrapIPV6Host(const QString &host) {
    if (!IsIpAddressV6(host)) return host;
    QString bare = host;
    return u'[' + UnwrapIPV6Host(bare) + u']';
}

QString DisplayAddress(const QString &host, int port) {
    if (host.isEmpty() && port == 0) return {};
    return WrapIPV6Host(host) + u':' + QString::number(port);
}

QString DisplayDest(const QString &destination, const QString &domain) {
    const bool known = domain.isEmpty() || destination.section(u':', 0, 0) == domain;
    return known ? destination : u"%1 (%2)"_s.arg(destination, domain);
}

int MkPort(const QString &address) {
    return takePort(address)->serverPort();
}

QList<int> MkManyPorts(int count, const QString &address) {
    std::vector<std::unique_ptr<QTcpServer>> taken; // together, so that no port is given out twice
    QList<int> ports;
    for (int i = 0; i < count; ++i) ports << taken.emplace_back(takePort(address))->serverPort();
    return ports;
}
