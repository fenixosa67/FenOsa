// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/BackupParts.h"

#include <QString>
#include <QStringList>

// Backups in a file: making one, looking into it, restoring it. Functions that can fail return an error text, empty on success. It is
// in English and equal to what the settings window has translations for.
namespace Engine::BackupArchive {
    struct Info {
        quint32 formatVersion = 0;
        QString createdAt; // as the archive has it: local time, Qt::TextDate
        QString platform;
        Configs::BackupParts available;
        // Empty for archives made before FenOsa recorded them.
        QString deviceName;
        QString appVersion;
    };

    struct Device {
        QString id;
        QString name;
    };

    // How this device is called in backups. Its id is made up and saved on first use. Main thread.
    Device ThisDevice();

    // Settings (their keys in the database) that belong to this device: never put into a backup and never taken from one.
    const QStringList &DeviceLocalSettingKeys();

    // Call it on the main thread before Build: this device gets its id, and settings that go into the backup are saved first.
    void Prepare(const Configs::BackupParts &parts);

    // Writes the parts to a .fenosabackup file. `written` gets those that are really in it: icons only when there are any.
    // Any thread.
    QString Build(const Configs::BackupParts &parts, const QString &path, Configs::BackupParts *written = nullptr);

    // Reads what an archive says about itself and checks that it is whole. Any thread.
    QString Inspect(const QString &path, Info *info);

    struct ApplyResult {
        Configs::BackupParts restored;
        int skippedRules = 0;
        bool refused = false; // the archive as a whole, for what is in it; FenOsa did not fail
    };

    // Replaces the chosen parts with the archive's. Settings in `preservedSettingKeys` stay as they are, and so do those of this
    // device; ids that lead nowhere afterwards are reset. The program has to restart then, and until it does no settings are saved.
    // untrusted: a remote client has sent the archive. If it has something that an import would refuse (programs to run, local
    // files to read, subscriptions not from the web), it is refused before anything changes.
    // Main thread, while no profile runs.
    QString Apply(const QString &path, const Configs::BackupParts &parts, const QStringList &preservedSettingKeys, ApplyResult *result,
                  bool untrusted = false);

    // Only the check of an untrusted archive, to refuse it before anything has to stop for Apply. `refused` tells a refusal from
    // an archive that cannot be read. Any thread.
    QString CheckUntrusted(const QString &path, const Configs::BackupParts &parts, bool *refused);

    // In the API: profiles, routes, settings, otp, ip_lists, icons.
    QStringList PartNames(const Configs::BackupParts &parts);

    // False when there is a name that nobody knows; the first such one goes to `unknown`.
    bool PartsFromNames(const QStringList &names, Configs::BackupParts *parts, QString *unknown);

    // A new name in the folder for temporary files, which is emptied at every start.
    QString TempPath(const QString &prefix);
}
