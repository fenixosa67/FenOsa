// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QUrlQuery>

#include <optional>

#include "include/configs/common/XrayReport.h"
#include "include/configs/parts/Part.h"

namespace clash {
    struct Ech;
}

// "tlsSettings" and "realitySettings" of Xray.
namespace Configs {
    class xrayTLS {
    public:
        QString serverName;
        // Both are lists between commas.
        QString pinnedPeerCertSha256;
        QString verifyPeerCertByName;
        QStringList alpn;
        QString fingerprint;
        // Between colons.
        QString cipherSuites;
        // In base64, or "name+https://server/path" to ask that DNS server for it.
        QString echConfigList;
        bool useSystemCA = false;
        bool allowInsecure = false;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void readClash(const clash::Entry &entry);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
        [[nodiscard]] QJsonObject build() const;
        void check(const XrayReport &report, const QString &serverAddress) const;
    };

    class xrayReality {
    public:
        QString serverName;
        QString fingerprint;
        // The public key of the server, as Xray calls it now.
        QString password;
        QString shortId;
        QString spiderX;
        QString mldsa65Verify;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void readClash(const clash::Entry &entry);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
        [[nodiscard]] QJsonObject build() const;
        void check(const XrayReport &report) const;
    };

    // What Clash knows of ECH, for echConfigList. It has another way to ask the DNS, which is reported, unless that was done before.
    QString XrayEchFromClash(const std::optional<clash::Ech> &options, const QString &field, bool isReported = true);

    namespace Checks {
        QString XrayFingerprint(const QString &name, bool isReality);
        QString XrayPinnedSha256(const QString &pins);
    }
}
