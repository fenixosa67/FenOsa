// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/WebDavIndex.h"

#include "include/base/UserLog.h"

#include <QJsonDocument>
#include <QObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <utility>

namespace Engine::WebDav {
    namespace {
        using WebDavBackup::Entry;

        constexpr int webDavIndexFormat = 1;
        constexpr qsizetype webDavIndexLength = 1000;
        constexpr int webDavIndexAttempts = 4;

        const struct {
            QLatin1String key;
            QString Entry::*text;
        } webDavEntryTexts[] = {
            {QLatin1String("file"), &Entry::file},
            {QLatin1String("sha256"), &Entry::sha256},
            {QLatin1String("device_id"), &Entry::deviceId},
            {QLatin1String("device_name"), &Entry::deviceName},
            {QLatin1String("platform"), &Entry::platform},
            {QLatin1String("app_version"), &Entry::appVersion},
        };

        QDateTime creationOf(const QJsonObject &json) {
            const auto date = QDateTime::fromString(json["created_at"].toString(), Qt::ISODate);
            return date.isValid() ? date.toUTC() : QDateTime();
        }

        QJsonObject jsonOf(const Entry &entry) {
            QJsonObject json{
                {"created_at", entry.createdAt.toString(Qt::ISODate)},
                {"size", entry.size},
                {"parts", QJsonArray::fromStringList(entry.parts)},
            };
            for (const auto &[key, text] : webDavEntryTexts) json.insert(key, entry.*text);
            return json;
        }

        Entry entryOf(const QJsonObject &json) {
            static const QRegularExpression checksum(QStringLiteral("^[0-9a-f]{64}$"));
            Entry entry;
            for (const auto &[key, text] : webDavEntryTexts) entry.*text = json[key].toString();
            entry.sha256 = entry.sha256.toLower();
            if (!checksum.match(entry.sha256).hasMatch()) entry.sha256.clear();
            entry.createdAt = creationOf(json);
            entry.size = std::max<qint64>(json["size"].toInteger(-1), -1);
            for (const auto &part : json["parts"].toArray())
                if (part.isString()) entry.parts << part.toString();
            entry.indexed = true;
            return entry;
        }
    }

    Index::State Index::read() {
        const auto answer = folder.server().fetch({.url = folder.fileUrl(QStringLiteral("fenosa_backups.json"))});
        if (answer.status == 404) return {};
        if (answer.status != 200) throw answer.failure();
        State state;
        // A damaged list counts as an empty one, and the next backup puts it right.
        state.root = QJsonDocument::fromJson(answer.body).object();
        state.exists = true;
        // A weak one is not for comparing before a change.
        if (!answer.etag.startsWith("W/")) state.etag = answer.etag;
        return state;
    }

    QList<Entry> Index::entries() {
        QList<Entry> entries;
        for (const auto &item : read().root["backups"].toArray()) {
            auto entry = entryOf(item.toObject());
            if (IsBackupName(entry.file)) entries << std::move(entry);
        }
        return entries;
    }

    void Index::add(const Entry &entry) { update(entry.file, jsonOf(entry)); }

    void Index::remove(const QString &file) { update(file, {}); }

    void Index::update(const QString &file, const QJsonObject &entry) {
        for (int attempt = 1; attempt <= webDavIndexAttempts; ++attempt) {
            auto state = read();
            if (const int format = state.root["format"].toInt(webDavIndexFormat); format > webDavIndexFormat) {
                LogForUser(QStringLiteral("[Backup] The WebDAV backup list uses format %1, newer than this FenOsa writes; left it unchanged.")
                                .arg(format));
                return;
            }
            state.root["format"] = webDavIndexFormat;
            state.root["backups"] = updated(state.root["backups"].toArray(), file, entry);

            // Another device may change the list at the same time, and then it is read again. The last attempt does without the
            // condition, for servers that never find it met.
            Http::Headers condition;
            if (attempt < webDavIndexAttempts) {
                if (!state.etag.isEmpty()) condition = {{"If-Match", state.etag}};
                else if (!state.exists) condition = {{"If-None-Match", "*"}};
            }
            const auto answer = write(state.root, condition);
            if (answer.succeeded()) return;
            if (answer.status != 412) throw answer.failure();
        }
        throw Failure{QObject::tr("The backup list kept changing while it was being updated.")};
    }

    QJsonArray Index::updated(const QJsonArray &old, const QString &file, const QJsonObject &entry) {
        QSet<QString> open; // backups that still need an entry
        for (const auto &backup : folder.backups()) open.insert(backup.name);
        open.remove(file);

        QList<QJsonObject> entries;
        if (!entry.isEmpty()) entries << entry;
        for (const auto &item : old) {
            const auto known = item.toObject();
            if (open.remove(known["file"].toString())) entries << known;
        }
        std::ranges::stable_sort(entries, &IsNewer, &creationOf);
        QJsonArray list;
        for (const auto &one : std::as_const(entries).first(std::min(entries.size(), webDavIndexLength))) list.append(one);
        return list;
    }

    Answer Index::write(const QJsonObject &root, const Http::Headers &condition) {
        return folder.server().send({
            .method = "PUT",
            .url = folder.fileUrl(QStringLiteral("fenosa_backups.json")),
            .headers = Http::Headers{{"Content-Type", "application/json"}} + condition,
            .body = QJsonDocument(root).toJson(QJsonDocument::Compact),
        });
    }
}
