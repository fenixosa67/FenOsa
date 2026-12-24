// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QLatin1String>
#include <QString>
#include <QStringView>

#include <cstring>

// The only place that knows names FenOsa does not own.
//
// 1. Names written by versions made before the project had its own identity. They are read, never written, so links,
//    backups and icons people already have keep working. Remove an entry only together with a migration.
// 2. Names defined by other programs (the control program and its wire protocol). They are not ours to rename.
namespace Fenosa::Compat {
    inline constexpr QLatin1String kLinkScheme("fenosa");
    inline constexpr QLatin1String kOldLinkScheme("throne");

    inline bool isLinkScheme(QStringView scheme) {
        return scheme.compare(kLinkScheme, Qt::CaseInsensitive) == 0 || scheme.compare(kOldLinkScheme, Qt::CaseInsensitive) == 0;
    }

    // "<scheme>://<command>/..." with our scheme or the old one; an empty command accepts any.
    inline bool isLink(QStringView text, QLatin1String command = {}) {
        const auto separator = text.indexOf(QLatin1String("://"));
        if (separator <= 0 || !isLinkScheme(text.first(separator))) return false;
        const auto rest = text.sliced(separator + 3);
        if (command.isEmpty()) return true;
        return rest.size() > command.size() && rest.startsWith(command, Qt::CaseInsensitive) && rest.at(command.size()) == u'/';
    }

    inline QString link(QLatin1String command, QLatin1String payload) {
        return kLinkScheme + QLatin1String("://") + command + QLatin1Char('/') + payload;
    }

    // "kind" of a shared routing profile.
    inline constexpr QLatin1String kRouteShareKind("fenosa-route-profile");
    inline constexpr QLatin1String kOldRouteShareKind("throne-route-profile");

    // Tag of the ad-block rule-set; a saved rule may name it.
    inline constexpr QLatin1String kOldAdblockRuleSet("throne-adblocksingbox");

    // What the V2RayN schema of a vmess link cannot hold.
    inline constexpr QLatin1String kVmessExtra("fenosaExtra");
    inline constexpr QLatin1String kOldVmessExtra("throneExtra");

    inline QString vmessExtra(const QJsonObject &object) {
        const auto extra = object.value(kVmessExtra).toString();
        return extra.isEmpty() ? object.value(kOldVmessExtra).toString() : extra;
    }

    inline constexpr int kBackupMagicSize = 4;
    inline constexpr char kBackupMagic[] = "FNSA";
    inline constexpr char kOldBackupMagic[] = "THRN";
    inline bool isBackupMagic(const char (&magic)[kBackupMagicSize]) {
        return std::memcmp(magic, kBackupMagic, kBackupMagicSize) == 0 || std::memcmp(magic, kOldBackupMagic, kBackupMagicSize) == 0;
    }

    inline constexpr QLatin1String kBackupSuffix(".fenosabackup");
    inline constexpr QLatin1String kOldBackupSuffix(".thrbackup");

    inline bool isBackupFileName(QStringView name) {
        return name.endsWith(kBackupSuffix, Qt::CaseInsensitive) || name.endsWith(kOldBackupSuffix, Qt::CaseInsensitive);
    }

    // The custom tray icon of the "connected" state.
    inline constexpr QLatin1String kRunningIcon("FenOsa.png");
    inline constexpr QLatin1String kOldRunningIcon("Throne.png");

    // Key derivation labels of the remote API, version 1: both ends must use the same bytes, and the other end is
    // github.com/throneproj/Throne-api.
    inline constexpr char kApiClientLabel[] = "throne-api/1 c2s";
    inline constexpr char kApiServerLabel[] = "throne-api/1 s2c";

    // Variables that the control program (shipped as fenosactl, built from the same repository) reads.
    inline constexpr QLatin1String kControlAddress("THRONE_ADDR");
    inline constexpr QLatin1String kControlKey("THRONE_KEY");
    inline constexpr QLatin1String kControlKeyFile("THRONE_KEY_FILE");
    inline constexpr QLatin1String kControlSourceUrl("https://github.com/throneproj/Throne-api");
}
