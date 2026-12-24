// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/WebDavBackup.h"

#include "FenOsaVersion.h"
#include "include/base/Compatibility.h"
#include "include/database/DatabaseManager.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/services/BackupArchive.h"
#include "include/engine/services/WebDavFolder.h"
#include "include/engine/services/WebDavIndex.h"

#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QObject>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSysInfo>
#include <QTimeZone>

#include <algorithm>

namespace Engine::WebDavBackup {
    namespace {
        using WebDav::Failure;

        // While a big file is on its way a server may say nothing for longer, for example until it has stored it.
        constexpr int transferSilenceMs = 120000;
        constexpr qint64 biggestBackup = 1024LL * 1024 * 1024;

        // Why the work could not be finished; empty when it was.
        template<typename Work>
        QString failureOf(const Work &work) {
            try {
                work();
                return {};
            } catch (const Failure &failure) {
                return failure.text;
            }
        }

        void requireBackupName(const QString &name) {
            if (!WebDav::IsBackupName(name)) throw Failure{QObject::tr("The backup's file name is not safe to use.")};
        }

        // Made of the version, the time in UTC and something by chance: two devices may upload in the same second.
        QString newBackupName(const QDateTime &now) {
            static const QRegularExpression unsafe(QStringLiteral("[^A-Za-z0-9._-]"));
            const auto version = QStringLiteral(FENOSA_VERSION).replace(unsafe, QStringLiteral("-"));
            const auto chance = QStringLiteral("%1").arg(QRandomGenerator::global()->bounded(0x10000), 4, 16, QLatin1Char('0'));
            return QStringLiteral("fenosa_backup_%1_%2_%3").arg(version, now.toString(QStringLiteral("yyyyMMdd_HHmmss")), chance) +
                   Fenosa::Compat::kBackupSuffix;
        }

        // The time in such a name.
        QDateTime timeInName(const QString &name) {
            static const QRegularExpression stamp(QStringLiteral(R"((\d{8})_(\d{6}))"));
            const auto match = stamp.match(name);
            const auto date = QDate::fromString(match.captured(1), QStringLiteral("yyyyMMdd"));
            const auto time = QTime::fromString(match.captured(2), QStringLiteral("HHmmss"));
            return date.isValid() && time.isValid() ? QDateTime(date, time, QTimeZone::utc()) : QDateTime();
        }

        // What is known of a backup that is not on the list.
        Entry unlistedEntry(const WebDav::File &file) {
            Entry entry;
            entry.file = file.name;
            entry.deviceName = QObject::tr("Unknown device");
            return entry;
        }

        // The fingerprint of the file, which is at its beginning again afterwards.
        QString checksumOf(QFile &file) {
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (!hash.addData(&file) || !file.seek(0)) throw Failure{QObject::tr("Could not read the backup file: %1").arg(file.errorString())};
            return QString::fromLatin1(hash.result().toHex());
        }

        Entry upload(WebDav::Folder &folder, const Config &config, const QString &localPath, const QStringList &parts) {
            QFile file(localPath);
            if (!file.open(QIODevice::ReadOnly)) throw Failure{QObject::tr("Could not read the backup file: %1").arg(file.errorString())};
            const auto checksum = checksumOf(file);
            const auto now = QDateTime::currentDateTimeUtc();
            const Entry entry{
                .file = newBackupName(now),
                .createdAt = now,
                .size = file.size(),
                .sha256 = checksum,
                .deviceId = config.deviceId,
                .deviceName = config.deviceName,
                .platform = QSysInfo::kernelType(),
                .appVersion = QStringLiteral(FENOSA_VERSION),
                .parts = parts,
            };
            const auto answer = folder.server().send({
                .method = "PUT",
                .url = folder.fileUrl(entry.file),
                .headers = {{"Content-Type", "application/octet-stream"}},
                .file = &file,
                .silenceMs = transferSilenceMs,
            });
            if (!answer.succeeded()) throw answer.failure();
            return entry;
        }

        void download(WebDav::Folder &folder, const Entry &entry, const QString &localPath) {
            QFile file(localPath);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
                throw Failure{QObject::tr("Could not create a temporary file: %1").arg(file.errorString())};
            auto discard = qScopeGuard([&file] { file.remove(); });

            const auto notWritten = [&file] { return QObject::tr("Could not write the downloaded backup: %1").arg(file.errorString()); };
            QCryptographicHash hash(QCryptographicHash::Sha256);
            const auto answer = folder.server().fetch({
                .url = folder.fileUrl(entry.file),
                .receiver = [&](const QByteArray &piece) {
                    if (file.write(piece) != piece.size()) return notWritten();
                    hash.addData(piece);
                    return QString();
                },
                .maxAnswer = biggestBackup,
                .silenceMs = transferSilenceMs,
            });
            if (answer.status != 200) throw answer.failure();
            if (!file.flush()) throw Failure{notWritten()};

            // What is guessed about a backup says nothing about its content.
            const bool sameSize = !entry.indexed || entry.size < 0 || entry.size == file.size();
            const bool sameContent = !entry.indexed || entry.sha256.isEmpty() || entry.sha256 == QLatin1String(hash.result().toHex());
            if (!sameSize || !sameContent)
                throw Failure{QObject::tr("The downloaded backup does not match the backup list; it may have been replaced or damaged.")};
            discard.dismiss();
        }
    }

    Config FromSettings() {
        ENGINE_CHECK_MAIN_THREAD();
        const auto device = BackupArchive::ThisDevice();
        const auto &settings = *Configs::dataManager->settingsRepo;
        return {
            .server = settings.webdav_server,
            .user = settings.webdav_user,
            .pass = settings.webdav_pass,
            .path = settings.webdav_path,
            .useProxy = settings.webdav_use_proxy,
            .deviceId = device.id,
            .deviceName = device.name,
        };
    }

    QString Test(const Config &config) {
        return failureOf([&] { WebDav::Folder(config).create(); });
    }

    QString Upload(const Config &config, const QString &localPath, const QStringList &parts, QString *fileName, QString *indexWarning) {
        fileName->clear();
        indexWarning->clear();
        return failureOf([&] {
            WebDav::Folder folder(config);
            folder.create();
            const auto entry = upload(folder, config, localPath, parts);
            *fileName = entry.file;
            *indexWarning = failureOf([&] { WebDav::Index(folder).add(entry); });
        });
    }

    QString List(const Config &config, QList<Entry> *entries, QString *indexWarning) {
        entries->clear();
        indexWarning->clear();
        return failureOf([&] {
            WebDav::Folder folder(config);
            const auto files = folder.backups();
            if (files.isEmpty()) return;
            QHash<QString, Entry> listed;
            *indexWarning = failureOf([&] {
                for (const auto &entry : WebDav::Index(folder).entries())
                    if (!listed.contains(entry.file)) listed.insert(entry.file, entry);
            });
            for (const auto &file : files) {
                auto entry = listed.contains(file.name) ? listed.value(file.name) : unlistedEntry(file);
                if (entry.size < 0) entry.size = file.size;
                if (!entry.createdAt.isValid()) entry.createdAt = file.modified.isValid() ? file.modified : timeInName(file.name);
                entries->append(entry);
            }
            std::ranges::stable_sort(*entries, &WebDav::IsNewer, &Entry::createdAt);
        });
    }

    QString Download(const Config &config, const Entry &entry, const QString &localPath) {
        return failureOf([&] {
            requireBackupName(entry.file);
            WebDav::Folder folder(config);
            download(folder, entry, localPath);
        });
    }

    QString Delete(const Config &config, const Entry &entry, QString *indexWarning) {
        indexWarning->clear();
        return failureOf([&] {
            requireBackupName(entry.file);
            WebDav::Folder folder(config);
            const auto answer = folder.server().send({.method = "DELETE", .url = folder.fileUrl(entry.file)});
            // Gone is gone, whoever deleted it.
            if (!answer.succeeded() && answer.status != 404) throw answer.failure();
            *indexWarning = failureOf([&] { WebDav::Index(folder).remove(entry.file); });
        });
    }
}
