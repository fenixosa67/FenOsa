// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/BootRecord.h"

#include "include/base/Log.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>

namespace Headless {
    namespace {
        constexpr int bootRecordVersion = 1;
        constexpr qint64 largestBootRecord = 64 * 1024;
        constexpr int mostShakyBoots = 1000000;

        // The JSON of the file; otherwise what is wrong with it.
        QJsonObject loadBootRecord(QFile &file, QString &trouble) {
            if (!file.open(QIODevice::ReadOnly)) {
                trouble = QStringLiteral("cannot be read (%1)").arg(file.errorString());
                return {};
            }
            if (file.size() > largestBootRecord) {
                trouble = QStringLiteral("is too large");
                return {};
            }
            const auto document = QJsonDocument::fromJson(file.readAll());
            if (!document.isObject()) {
                trouble = QStringLiteral("is not valid JSON");
                return {};
            }
            const auto content = document.object();
            if (content.value(QLatin1String("version")).toInt() != bootRecordVersion) {
                trouble = QStringLiteral("has an unknown version");
                return {};
            }
            return content;
        }
    } // namespace

    BootRecord BootRecord::read(const QString &path) {
        BootRecord record;
        QFile file(path);
        if (!file.exists()) return record;
        QString trouble;
        const auto content = loadBootRecord(file, trouble);
        if (!trouble.isEmpty()) {
            LOG_WARN(QStringLiteral("[Resume] %1 %2; starting with a fresh record.").arg(QDir::toNativeSeparators(path), trouble));
            return record;
        }

        const auto resume = content.value(QLatin1String("resume")).toObject();
        record.profile = qMax(-1, resume.value(QLatin1String("profile")).toInt(-1));
        record.strikes = qBound(0, resume.value(QLatin1String("strikes")).toInt(), kMostStrikes);
        if (record.profile >= 0 && resume.value(QLatin1String("armed")).toBool()) {
            record.watchedSince = resume.value(QLatin1String("armed_at")).toInteger();
        }
        const auto boot = content.value(QLatin1String("boot")).toObject();
        record.bootOpen = boot.value(QLatin1String("open")).toBool();
        record.shakyBoots = qBound(0, boot.value(QLatin1String("unstable")).toInt(), mostShakyBoots);
        record.lastExit = content.value(QLatin1String("last_exit")).toObject();
        return record;
    }

    void BootRecord::write(const QString &path) const {
        QJsonObject content{
            {QStringLiteral("version"), bootRecordVersion},
            {QStringLiteral("resume"), QJsonObject{{QStringLiteral("profile"), profile},
                                                   {QStringLiteral("strikes"), strikes},
                                                   {QStringLiteral("armed"), watchedSince.has_value()},
                                                   {QStringLiteral("armed_at"), watchedSince.value_or(0)}}},
            {QStringLiteral("boot"), QJsonObject{{QStringLiteral("open"), bootOpen}, {QStringLiteral("unstable"), shakyBoots}}},
        };
        if (!lastExit.isEmpty()) content.insert(QStringLiteral("last_exit"), lastExit);

        QSaveFile file(path);
        const bool written = file.open(QIODevice::WriteOnly) &&
                             file.write(QJsonDocument(content).toJson(QJsonDocument::Compact) + '\n') >= 0 && file.commit();
        if (!written) LOG_WARN(QStringLiteral("[Resume] Cannot write %1: %2").arg(QDir::toNativeSeparators(path), file.errorString()));
    }

    void BootRecord::addStrike() {
        strikes = qMin(strikes + 1, kMostStrikes);
        watchedSince.reset();
    }

    void BootRecord::addShakyBoot() {
        shakyBoots = qMin(shakyBoots + 1, mostShakyBoots);
    }
} // namespace Headless
