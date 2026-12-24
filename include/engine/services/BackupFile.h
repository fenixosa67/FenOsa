// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/BackupParts.h"

#include <QByteArray>
#include <QLatin1String>
#include <QMap>
#include <QString>

#include <optional>

// The file format of a backup. Numbers are little-endian, and every text (UTF-16) and every block of data has its length in bytes
// in front of it:
//
//   magic, four letters
//   u32   version of the format
//   text  description, a JSON object
//   u32   number of entries, each of them a name (text) and its content (data):
//         "database"      an SQLite file with the parts that are rows
//         "icons/<name>"  a tray icon of the user
//
// Error texts are in English; the settings window knows them and shows its translations.
namespace Engine {
    // A part of a backup under the names that others know it by.
    struct BackupPartName {
        bool Configs::BackupParts::*part;
        QLatin1String api;
        QLatin1String file; // in the description
    };

    inline constexpr BackupPartName BackupPartNames[] = {
        {&Configs::BackupParts::profiles, QLatin1String("profiles"), QLatin1String("profiles")},
        {&Configs::BackupParts::routes, QLatin1String("routes"), QLatin1String("routes")},
        {&Configs::BackupParts::settings, QLatin1String("settings"), QLatin1String("settings")},
        {&Configs::BackupParts::otp, QLatin1String("otp"), QLatin1String("otp")},
        {&Configs::BackupParts::ipLists, QLatin1String("ip_lists"), QLatin1String("ipLists")},
        {&Configs::BackupParts::icons, QLatin1String("icons"), QLatin1String("icons")},
    };

    struct BackupContents {
        quint32 formatVersion = 0;

        // Where it comes from. Old versions did not write down the device.
        QString createdAt; // local time, as Qt::TextDate
        QString platform;
        QString appVersion;
        QString deviceId;
        QString deviceName;

        // After reading: what can be restored from it.
        Configs::BackupParts parts;

        std::optional<QByteArray> database = {};
        // By their names in the file. Whoever made it chose them, so they are not to be used as paths unseen.
        QMap<QString, QByteArray> icons = {};
    };

    // Both return an error text, empty on success, and may be called from any thread.

    // Without `withData` only the names of the entries are read and their contents are left empty, which is fast for a big file.
    QString ReadBackupFile(const QString &path, BackupContents *contents, bool withData = true);

    // Whatever was at the path stays there until the whole file is written.
    QString WriteBackupFile(const QString &path, const BackupContents &contents);
}
