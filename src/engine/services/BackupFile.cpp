// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/BackupFile.h"

#include "include/base/Compatibility.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QtEndian>

#include <algorithm>
#include <utility>

namespace Engine {
    namespace {
        constexpr quint32 newestBackupFormat = 2; // the first one knew neither parts nor devices
        constexpr int backupContentVersion = 2;
        constexpr quint32 nullBackupBlock = 0xFFFFFFFF; // instead of a length: there is no text or data at all
        constexpr quint32 longBackupBlock = 0xFFFFFFFE; // newer writers put a longer length after this one

        constexpr QLatin1String backupDatabaseEntry("database");
        constexpr QLatin1String backupIconEntry("icons/");

        QString damagedBackup() { return QStringLiteral("The backup file is damaged or incomplete."); }

        // Takes a file apart. Somebody else may have made it, so no length in it is believed: nothing is asked for that the file
        // does not have. After the first mistake everything is empty and `broken` stays set.
        class BackupReader {
        public:
            explicit BackupReader(QFile &source) : file(source), left(source.size()) {}

            [[nodiscard]] bool isBroken() const { return broken; }

            QByteArray bytes(qint64 count) {
                if (!has(count)) return {};
                auto data = file.read(count);
                if (data.size() == count) return data;
                broken = true;
                return {};
            }

            quint32 number() {
                const auto raw = bytes(sizeof(quint32));
                return raw.isEmpty() ? 0 : qFromLittleEndian<quint32>(raw.constData());
            }

            QString text() {
                const auto raw = bytes(blockLength());
                if (raw.size() % 2 != 0) broken = true;
                QString text(raw.size() / 2, Qt::Uninitialized);
                qFromLittleEndian<quint16>(raw.constData(), text.size(), text.data());
                return broken ? QString() : text;
            }

            QByteArray data() { return bytes(blockLength()); }

            void skipData() {
                const auto length = blockLength();
                if (has(length) && !file.seek(file.pos() + length)) broken = true;
            }

        private:
            QFile &file;
            qint64 left;
            bool broken = false;

            bool has(qint64 count) {
                if (count > left) broken = true;
                if (broken) return false;
                left -= count;
                return true;
            }

            qint64 blockLength() {
                const auto length = number();
                return length == nullBackupBlock ? 0 : length;
            }
        };

        class BackupWriter {
        public:
            explicit BackupWriter(QIODevice &target) : device(target) {}

            [[nodiscard]] bool isBroken() const { return broken; }

            void bytes(const QByteArray &data) {
                if (!broken && device.write(data) != data.size()) broken = true;
            }

            void number(quint32 value) {
                QByteArray raw(sizeof(value), Qt::Uninitialized);
                qToLittleEndian(value, raw.data());
                bytes(raw);
            }

            void text(const QString &text) {
                QByteArray raw(text.size() * 2, Qt::Uninitialized);
                qToLittleEndian<quint16>(text.constData(), text.size(), raw.data());
                data(raw);
            }

            void data(const QByteArray &data) {
                if (data.size() >= static_cast<qint64>(longBackupBlock)) broken = true;
                number(static_cast<quint32>(data.size()));
                bytes(data);
            }

        private:
            QIODevice &device;
            bool broken = false;
        };

        QJsonObject backupDescription(const BackupContents &contents) {
            QJsonObject parts;
            for (const auto &name : BackupPartNames) parts.insert(name.file, contents.parts.*name.part);
            return {
                {"backup_version", backupContentVersion},
                {"created_at", contents.createdAt},
                {"platform", contents.platform},
                {"app_version", contents.appVersion},
                {"device", QJsonObject{{"id", contents.deviceId}, {"name", contents.deviceName}}},
                {"parts", parts},
            };
        }

        void readBackupDescription(const QJsonObject &description, BackupContents &contents) {
            contents.createdAt = description["created_at"].toString();
            contents.platform = description["platform"].toString();
            contents.appVersion = description["app_version"].toString();
            const auto device = description["device"].toObject();
            contents.deviceId = device["id"].toString();
            contents.deviceName = device["name"].toString();
        }

        // Only what is really there, whatever the description says.
        Configs::BackupParts restorableParts(const BackupContents &contents, const QJsonObject &description) {
            const bool toldApart = contents.formatVersion >= 2 && description.contains("parts");
            const auto told = description["parts"].toObject();
            // Older files hold everything that there was then.
            Configs::BackupParts then{.profiles = true, .routes = true, .settings = true, .icons = true};
            Configs::BackupParts parts;
            for (const auto &name : BackupPartNames) {
                const bool present = name.part == &Configs::BackupParts::icons ? !contents.icons.isEmpty() : contents.database.has_value();
                parts.*name.part = present && (toldApart ? told[name.file].toBool() : then.*name.part);
            }
            return parts;
        }

        void readBackupEntries(BackupReader &reader, BackupContents &contents, bool withData) {
            for (auto entries = reader.number(); entries > 0 && !reader.isBroken(); --entries) {
                const auto name = reader.text();
                QByteArray data;
                if (withData) data = reader.data();
                else reader.skipData();
                if (name == backupDatabaseEntry) contents.database = data;
                else if (name.startsWith(backupIconEntry)) contents.icons.insert(name.sliced(backupIconEntry.size()), data);
            }
        }
    }

    QString ReadBackupFile(const QString &path, BackupContents *contents, bool withData) {
        *contents = {};
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return QStringLiteral("Cannot open backup file: %1").arg(path);

        BackupReader reader(file);
        char magic[Fenosa::Compat::kBackupMagicSize] = {};
        const auto start = reader.bytes(sizeof(magic));
        std::copy(start.cbegin(), start.cend(), magic);
        const auto version = reader.number();
        if (reader.isBroken() || !Fenosa::Compat::isBackupMagic(magic)) return QStringLiteral("Not a valid FenOsa backup file.");
        if (version < 1 || version > newestBackupFormat)
            return QStringLiteral("Unsupported backup format version: %1.\n"
                                  "This backup may have been created with a newer version of the application.")
                .arg(version);

        BackupContents found;
        found.formatVersion = version;
        const auto text = reader.text();
        readBackupEntries(reader, found, withData);
        const auto description = QJsonDocument::fromJson(text.toUtf8());
        if (reader.isBroken() || (!text.isEmpty() && !description.isObject())) return damagedBackup();

        readBackupDescription(description.object(), found);
        found.parts = restorableParts(found, description.object());
        *contents = std::move(found);
        return {};
    }

    QString WriteBackupFile(const QString &path, const BackupContents &contents) {
        QSaveFile file(path);
        const auto failure = [&path] { return QStringLiteral("Cannot write to: %1").arg(path); };
        if (!file.open(QIODevice::WriteOnly)) return failure();

        BackupWriter writer(file);
        writer.bytes(QByteArray(Fenosa::Compat::kBackupMagic, Fenosa::Compat::kBackupMagicSize));
        writer.number(newestBackupFormat);
        writer.text(QString::fromUtf8(QJsonDocument(backupDescription(contents)).toJson(QJsonDocument::Compact)));
        writer.number(static_cast<quint32>((contents.database ? 1 : 0) + contents.icons.size()));
        if (contents.database) {
            writer.text(backupDatabaseEntry);
            writer.data(*contents.database);
        }
        for (auto icon = contents.icons.cbegin(); icon != contents.icons.cend(); ++icon) {
            writer.text(backupIconEntry + icon.key());
            writer.data(icon.value());
        }
        return writer.isBroken() || !file.commit() ? failure() : QString();
    }
}
