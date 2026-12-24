// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

#include <memory>

// The DNS resolvers that a tunnel through DNS talks to: lines typed by the user, an IP list of the program, or both.
namespace Configs {
    struct ResolverSource {
        QStringList lines;
        // Its addresses are read whenever a config is built, so a changed list needs no change here.
        int ipListId = -1;

        // Remarks and blank lines do not count.
        [[nodiscard]] bool IsEmpty() const;

        bool operator==(const ResolverSource &other) const = default;
    };

    enum class ResolverFlavor {
        Dnstt,
        // The same for both kinds of VayDNS, with a lower limit.
        VayDns,
        MasterDns,
        // The xdns mask of Xray. An address by itself is udp://, and the port of udp and tcp is 53.
        Xdns,
    };

    struct ResolverBuild {
        QJsonArray resolvers;
        QString error;
        // Addresses beyond the limit. They are left out here or, for MasterDNS, by the core.
        qint64 skipped = 0;
    };

    // Without any resolver the system's is used. Xdns has no such thing and gets an empty list.
    ResolverBuild BuildResolvers(const ResolverSource &source, ResolverFlavor flavor, const QString &owner, int domains = 1);

    // How many are used, lines before the IP list. The domains of a MasterDNS server share its limit.
    int ResolverLimit(ResolverFlavor flavor, int domains = 1);

    // A resolver of the sing-box configuration as a line. `why`: what is wrong with it or did not fit.
    QString DnsttResolverObjectLine(const QJsonObject &object, bool *tcpFallback, QString *why);

    // Drops bad lines at import. A saved profile keeps them, for its owner to see.
    QStringList ImportResolverLines(const QStringList &lines, ResolverFlavor flavor, const QString &field);

    // The form that Xray gets; empty for a line that adds nothing.
    QString XdnsResolverAddress(const QString &line);

    struct ResolverSourceCache;

    // While it lives, this thread reads an IP list once and writes one line about it to the user's log. The outermost one counts;
    // without any, lists are read every time and nothing is logged.
    class ResolverSourceScope {
    public:
        ResolverSourceScope();
        ~ResolverSourceScope();
        Q_DISABLE_COPY_MOVE(ResolverSourceScope)

    private:
        std::unique_ptr<ResolverSourceCache> own;
    };

    namespace Checks {
        // tls:// and https:// may end in options of their own: ?sni=, insecure=, fp= and alpn=.
        QString DnsttResolverLine(const QString &line);
        QString MasterDnsResolverLine(const QString &line);
        QString XdnsResolverLine(const QString &line);
    }
}
