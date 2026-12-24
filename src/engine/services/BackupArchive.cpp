// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/BackupArchive.h"

#include "FenOsaVersion.h"
#include "include/base/Compatibility.h"
#include "include/base/UserLog.h"
#include "include/database/Choices.h"
#include "include/database/DatabaseManager.h"
#include "include/database/PartialCopy.h"
#include "include/database/SettingsRepo.h"
#include "include/database/SettingsSchema.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/services/BackupDatabase.h"
#include "include/engine/services/BackupFile.h"
#include "include/subscription/GroupUpdater.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSysInfo>
#include <QUuid>

#include <algorithm>
#include <exception>
#include <iterator>

namespace Engine::BackupArchive {
    namespace {
        using Configs::BackupParts;

        const QString backupIconFolder = QStringLiteral("icons");

        Device namedDevice(const Configs::SettingsRepo &settings) {
            const auto name = settings.device_name.trimmed();
            return {settings.device_id, name.isEmpty() ? QSysInfo::machineHostName() : name};
        }

        // The rows of the parts, as the bytes of a database file.
        QString snapshotInto(BackupContents &backup) {
            const BackupDatabase copy(QStringLiteral("backup-"));
            try {
                Configs::SaveParts(Configs::dataManager->getDatabase(), copy.path(), backup.parts, DeviceLocalSettingKeys());
            } catch (const std::exception &e) {
                return QStringLiteral("Failed to create database snapshot: %1").arg(QString::fromUtf8(e.what()));
            }
            backup.database = copy.content();
            return backup.database ? QString() : QStringLiteral("Failed to read database snapshot.");
        }

        QMap<QString, QByteArray> savedIcons() {
            QMap<QString, QByteArray> icons;
            for (const auto &entry : QDir(backupIconFolder).entryInfoList(QDir::Files)) {
                QFile file(entry.absoluteFilePath());
                if (!file.open(QIODevice::ReadOnly)) continue;
                const auto image = file.readAll();
                if (file.error() == QFileDevice::NoError) icons.insert(entry.fileName(), image);
            }
            return icons;
        }

        // The file that an icon of a backup belongs in, empty for one that FenOsa does not use. Only names from this list become
        // paths, so an entry like "../fenosa.db" gets nowhere.
        QString iconFileFor(const QString &name) {
            if (name == Fenosa::Compat::kOldRunningIcon) return Fenosa::Compat::kRunningIcon;
            // The window does not offer this one, but the tray shows it when it is there.
            return Configs::IconFiles.contains(name) || name == QLatin1String("Connecting.png") ? name : QString();
        }

        void restoreIcons(const QMap<QString, QByteArray> &icons) {
            const QDir folder(backupIconFolder);
            folder.mkpath(QStringLiteral("."));
            for (auto icon = icons.cbegin(); icon != icons.cend(); ++icon) {
                const auto &name = icon.key();
                if (name.isEmpty()) continue;
                const auto fileName = iconFileFor(name);
                if (fileName.isEmpty()) {
                    LogForUser(QStringLiteral("[Backup] Skipped icon \"%1\": not one of FenOsa's icon files.").arg(name.left(80).simplified()));
                    continue;
                }
                // Where both are, the tray shows the one with the new name.
                if (fileName != name && icons.contains(fileName)) continue;
                QSaveFile file(folder.filePath(fileName));
                if (!file.open(QIODevice::WriteOnly) || file.write(icon.value()) != icon.value().size() || !file.commit())
                    LogForUser(QStringLiteral("[Backup] Could not restore icon %1: %2").arg(name, file.errorString()));
            }
        }

        QStringList withDeviceKeys(QStringList keys) {
            const auto &own = DeviceLocalSettingKeys();
            std::ranges::copy_if(own, std::back_inserter(keys), [&keys](const QString &key) { return !keys.contains(key); });
            return keys;
        }

        QString restoreRows(const BackupContents &backup, const BackupParts &parts, const QStringList &keptSettings, bool untrusted,
                            ApplyResult &result) {
            const BackupDatabase source(QStringLiteral("restore-"));
            if (const auto error = source.take(backup.database.value_or(QByteArray())); !error.isEmpty()) return error;
            if (const auto refusal = untrusted ? source.refusalForRemote(parts) : QString(); !refusal.isEmpty()) {
                result.refused = true;
                return refusal;
            }

            // From here on things change.
            auto &settings = *Configs::dataManager->settingsRepo;
            settings.Save(); // settings that stay are taken from the database, not from memory
            try {
                result.skippedRules = Configs::RestoreParts(Configs::dataManager->getDatabase(), source.path(), parts, withDeviceKeys(keptSettings));
            } catch (const std::exception &e) {
                return QStringLiteral("Failed to restore database: %1").arg(QString::fromUtf8(e.what()));
            }
            settings.noSave = true; // memory still has the old settings, and they are saved at exit
            return {};
        }

        QString restoreParts(const QString &path, const BackupParts &parts, const QStringList &keptSettings, bool untrusted, ApplyResult &result) {
            // An update keeps servers and groups in memory and would write them over the restored ones.
            if (!Subscription::updater()->IsIdle()) return QStringLiteral("A subscription update is running; try again when it finishes.");
            BackupContents backup;
            if (const auto error = ReadBackupFile(path, &backup); !error.isEmpty()) return error;

            BackupParts lacking;
            for (const auto &[part, api, file] : BackupPartNames) lacking.*part = parts.*part && !(backup.parts.*part);
            if (lacking.any()) return QStringLiteral("The backup does not contain: %1").arg(PartNames(lacking).join(QStringLiteral(", ")));
            if (!parts.any()) return QStringLiteral("Select at least one part to restore.");

            if (parts.anyDb()) {
                if (const auto error = restoreRows(backup, parts, keptSettings, untrusted, result); !error.isEmpty()) return error;
            }
            if (parts.icons) restoreIcons(backup.icons);
            result.restored = parts;
            LogForUser(QStringLiteral("[Backup] Restored %1 from %2").arg(PartNames(parts).join(QStringLiteral(", ")), QFileInfo(path).fileName()));
            return {};
        }
    }

    Device ThisDevice() {
        ENGINE_CHECK_MAIN_THREAD();
        auto &settings = *Configs::dataManager->settingsRepo;
        if (settings.device_id.isEmpty()) {
            settings.device_id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            settings.Save();
        }
        return namedDevice(settings);
    }

    const QStringList &DeviceLocalSettingKeys() {
        static const auto keys = Configs::SettingsSchema::KeysIn(Configs::SettingsSchema::Scope::Device);
        return keys;
    }

    void Prepare(const BackupParts &parts) {
        ENGINE_CHECK_MAIN_THREAD();
        ThisDevice();
        if (parts.settings) Configs::dataManager->settingsRepo->Save();
    }

    QString Build(const BackupParts &parts, const QString &path, BackupParts *written) {
        if (written != nullptr) *written = {};
        if (!parts.any()) return QStringLiteral("Select at least one part to include in the backup.");

        const auto device = namedDevice(*Configs::dataManager->settingsRepo);
        BackupContents backup{
            .createdAt = QDateTime::currentDateTime().toString(Qt::TextDate),
            .platform = QSysInfo::kernelType(),
            .appVersion = QStringLiteral(FENOSA_VERSION),
            .deviceId = device.id,
            .deviceName = device.name,
            .parts = parts,
        };
        if (parts.anyDb()) {
            if (const auto error = snapshotInto(backup); !error.isEmpty()) return error;
        }
        if (parts.icons) backup.icons = savedIcons();
        backup.parts.icons = !backup.icons.isEmpty();
        if (!backup.parts.any()) return QStringLiteral("There is nothing to back up");

        if (const auto error = WriteBackupFile(path, backup); !error.isEmpty()) return error;
        if (written != nullptr) *written = backup.parts;
        return {};
    }

    QString Inspect(const QString &path, Info *info) {
        BackupContents backup;
        if (const auto error = ReadBackupFile(path, &backup, false); !error.isEmpty()) return error;
        if (!backup.parts.any()) return QStringLiteral("This backup file does not contain any restorable data.");
        if (info != nullptr) *info = {backup.formatVersion, backup.createdAt, backup.platform, backup.parts, backup.deviceName, backup.appVersion};
        return {};
    }

    QString Apply(const QString &path, const BackupParts &parts, const QStringList &preservedSettingKeys, ApplyResult *result, bool untrusted) {
        ENGINE_CHECK_MAIN_THREAD();
        ApplyResult reached;
        const auto error = restoreParts(path, parts, preservedSettingKeys, untrusted, reached);
        if (result != nullptr) *result = reached;
        return error;
    }

    QString CheckUntrusted(const QString &path, const BackupParts &parts, bool *refused) {
        *refused = false;
        if (!parts.profiles && !parts.routes) return {};
        BackupContents backup;
        if (const auto error = ReadBackupFile(path, &backup); !error.isEmpty()) return error;
        const BackupDatabase source(QStringLiteral("check-"));
        if (const auto error = source.take(backup.database.value_or(QByteArray())); !error.isEmpty()) return error;
        const auto refusal = source.refusalForRemote(parts);
        *refused = !refusal.isEmpty();
        return refusal;
    }

    QStringList PartNames(const BackupParts &parts) {
        QStringList names;
        for (const auto &name : BackupPartNames)
            if (parts.*name.part) names << name.api;
        return names;
    }

    bool PartsFromNames(const QStringList &names, BackupParts *parts, QString *unknown) {
        BackupParts chosen;
        for (const auto &name : names) {
            const auto known = std::ranges::find(BackupPartNames, name, &BackupPartName::api);
            if (known == std::end(BackupPartNames)) {
                if (unknown != nullptr) *unknown = name;
                return false;
            }
            chosen.*known->part = true;
        }
        if (parts != nullptr) *parts = chosen;
        return true;
    }

    QString TempPath(const QString &prefix) {
        const QDir folder(QDir::current().absoluteFilePath(QStringLiteral("temp")));
        folder.mkpath(QStringLiteral("."));
        return folder.filePath(prefix + QUuid::createUuid().toString(QUuid::WithoutBraces));
    }
}
