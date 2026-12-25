// FenOsa · 2026-12-25 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QRegularExpression>
#include <QString>
#include <QUrl>
#include <QVersionNumber>

namespace Fenosa {
    // A version on GitHub that is newer than this one, with the file for this computer. Empty if there is none.
    struct Release {
        QString version;
        QString url;
        QByteArray sha256;
    };

    // GitHub answers a request for a file of the latest release with the address of that release, and it has the version. Its API
    // would say more, but it counts requests: behind one address of a VPN or of a mobile network others have used them up.
    // After the repository gets another name GitHub leads to it from the old one, so only the host has to stay the same.
    inline QString tagIn(const QUrl &address, const QString &releases) {
        const QUrl start(releases);
        if (address.scheme() != start.scheme() || address.authority() != start.authority()) return {};
        static const QRegularExpression tag(QStringLiteral("/download/(v?[0-9]+\\.[0-9]+\\.[0-9]+)/SHA256SUMS$"));
        return tag.match(address.path()).captured(1);
    }

    // sums is the file SHA256SUMS of the release.
    inline Release newerRelease(const QString &tag, const QByteArray &sums, const QString &current, const QString &asset, const QString &releases) {
        static const QRegularExpression version(QStringLiteral("^v?([0-9]+\\.[0-9]+\\.[0-9]+)$"));
        const auto latest = version.match(tag).captured(1);
        const auto installed = version.match(current).captured(1);
        if (latest.isEmpty() || installed.isEmpty() || QVersionNumber::fromString(latest) <= QVersionNumber::fromString(installed)) return {};
        static const QRegularExpression entry(QStringLiteral("^([a-f0-9]{64}) [ *](.+)$"));
        for (const auto &line : sums.split('\n')) {
            const auto found = entry.match(QString::fromLatin1(line.trimmed()));
            if (found.captured(2) != asset) continue;
            return {latest, releases + QStringLiteral("/download/") + tag + u'/' + asset, found.captured(1).toLatin1()};
        }
        return {};
    }
} // namespace Fenosa
