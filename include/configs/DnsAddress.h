// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace Configs {
    // A site with fixed addresses.
    struct PredefinedDNSEntry {
        QString domain;
        QStringList v4;
        QStringList v6;
    };

    // Lines of a hosts file: an address, the sites it belongs to, "#" starts a comment. A site named
    // in several lines collects their addresses.
    bool ParsePredefinedDNS(const QStringList &lines, QList<PredefinedDNSEntry> &out, QString *error = nullptr);

    // A length of time as sing-box writes it: "1h30m", units ns, us, ms, s, m, h, d.
    bool IsValidDuration(const QString &text);

    struct DnsAddress {
        QString type;
        QString server;
        int port = 0; // 0 is the usual one of the type
        QString path;
        QString iface; // for DHCP; empty lets the core choose
    };

    // "local", "dhcp://auto", "dhcp://<interface>", "udp|tcp|tls|quic://host[:port]",
    // "https|h3://host[:port][/path]", or a bare "host[:port]", which is UDP.
    bool ParseDnsAddress(const QString &text, DnsAddress *out, QString *why = nullptr);

    // A setting may hold several addresses separated by commas; they are asked at the same time and
    // the first real answer wins.
    QStringList SplitDnsAddresses(const QString &text);
    QString NormalizeDnsAddressList(const QString &text);

    // What is wrong with the list, naming the address when there are several; empty when it is fine.
    QString DnsAddressListProblem(const QString &text);
} // namespace Configs
