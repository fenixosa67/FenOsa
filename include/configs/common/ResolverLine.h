// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QStringList>

#include "include/configs/common/ResolverSource.h"

namespace Configs {
    // One line of a resolver list, taken apart.
    struct ResolverLine {
        enum class Kind { Nothing, System, Address, Range, Url };

        Kind kind = Kind::Nothing;
        // Why it cannot be used. The rest does not count then.
        QString problem;

        QString scheme;
        QString host;
        bool isV6 = false;
        // 0 for the usual one.
        int port = 0;
        QString path;
        // Of a range: how long its network part is.
        int bits = 0;

        // The options of tls:// and https://.
        QString serverName;
        bool isInsecure = false;
        QString fingerprint;
        QStringList alpn;

        static ResolverLine read(const QString &line, ResolverFlavor flavor);
        // Of an IP list. False when it is of no use to this kind of tunnel.
        bool readEntry(const QString &addressOrRange, int entryPort, ResolverFlavor flavor);

        // Without those that name the network itself or everyone in it.
        [[nodiscard]] qint64 addressCount() const;
        // One after another, each as a line of its own. Only for the short ranges that dnstt and Xdns allow.
        [[nodiscard]] QList<ResolverLine> addresses() const;

        // As the program that runs the tunnel takes it.
        [[nodiscard]] QJsonValue built(ResolverFlavor flavor) const;

    private:
        [[nodiscard]] int hostBits() const { return (isV6 ? 128 : 32) - bits; }
        // An address or a range, and nothing else.
        bool readTarget(const QString &text);
        [[nodiscard]] QString rangeProblem(ResolverFlavor flavor) const;
        void readPlain(const QString &text, ResolverFlavor flavor);
        void readXdns(const QString &text);
        void readUrl(const QString &text, ResolverFlavor flavor);
        [[nodiscard]] QString readOptions(const QString &options);
        [[nodiscard]] QJsonObject builtTls() const;
    };
}
