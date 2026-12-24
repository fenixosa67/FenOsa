#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QVersionNumber>
#include <functional>

class QWidget;

namespace Fenosa {
    void watchReleases(QWidget *window, std::function<bool()> quit);

    struct Release {
        QString version;
        QString url;
        QByteArray sha256;
        qint64 size = 0;
    };

    inline Release newerRelease(const QJsonObject &metadata, const QString &current, const QString &asset) {
        static const QRegularExpression version(QStringLiteral("^v?([0-9]+\\.[0-9]+\\.[0-9]+)$"));
        const auto tag = metadata["tag_name"].toString();
        const auto latest = version.match(tag).captured(1);
        const auto installed = version.match(current).captured(1);
        if (metadata["draft"].toBool() || metadata["prerelease"].toBool() || installed.isEmpty() ||
            QVersionNumber::fromString(latest) <= QVersionNumber::fromString(installed)) return {};
        const auto url = QStringLiteral("https://github.com/fenixosa67/FenOsa/releases/download/") + tag + "/" + asset;
        for (const auto &value : metadata["assets"].toArray()) {
            const auto item = value.toObject();
            if (item["name"].toString() != asset || item["browser_download_url"].toString() != url) continue;
            const auto digest = item["digest"].toString();
            const auto size = item["size"].toInteger();
            if (size <= 0 || size > 512 * 1024 * 1024 || !QRegularExpression("^sha256:[a-f0-9]{64}$").match(digest).hasMatch()) continue;
            return {latest, url, digest.mid(7).toLatin1(), size};
        }
        return {};
    }
}
