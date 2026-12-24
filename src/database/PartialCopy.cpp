// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/PartialCopy.h"

#include "include/base/Log.h"
#include "include/database/Choices.h"
#include "include/database/Database.h"

#include <3rdparty/SQLiteCpp/include/Backup.h>
#include <3rdparty/SQLiteCpp/include/sqlite3.h>

#include <algorithm>
#include <chrono>
#include <optional>
#include <thread>
#include <vector>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        using Names = std::vector<std::string>;

        // The rows of a table point at rows of the tables after it.
        const struct {
            bool BackupParts::*part;
            Names tables;
        } Contents[] = {
            {&BackupParts::profiles, {"profiles", "groups_order", "groups"}},
            {&BackupParts::routes, {"route_rules", "route_profiles"}},
            {&BackupParts::settings, {"settings", "markers"}},
            {&BackupParts::otp, {"otp_profiles"}},
            {&BackupParts::ipLists, {"ip_list_entries", "ip_scans" /* of earlier versions */, "ip_lists"}},
        };

        // The last id given out in each table, so that the number of a deleted row is not used again.
        const struct {
            bool BackupParts::*part;
            std::string counter, table;
        } Counters[] = {
            {&BackupParts::profiles, "profile_last_id", "profiles"},
            {&BackupParts::profiles, "group_last_id", "groups"},
            {&BackupParts::routes, "route_profile_last_id", "route_profiles"},
            {&BackupParts::otp, "otp_profile_last_id", "otp_profiles"},
            {&BackupParts::ipLists, "ip_list_last_id", "ip_lists"},
        };

        bool has(const Names &names, const std::string &name) {
            return std::ranges::find(names, name) != names.end();
        }

        // In the database "main", or in the copy that is attached to it as "bak". Nothing when there is no such table.
        Names columnsOf(SQLite::Database &db, const std::string &where, const std::string &table) {
            SQLite::Statement rows(db, "SELECT c.name FROM " + where + ".sqlite_master t, pragma_table_info(t.name, ?) c "
                                       "WHERE t.type = 'table' AND t.name = ?");
            rows.bind(1, where);
            rows.bind(2, table);
            Names columns;
            while (rows.executeStep()) columns.emplace_back(rows.getColumn(0).getText());
            return columns;
        }

        // The names come from a file that somebody else may have made.
        std::string quoted(const std::string &name) {
            std::string text = "\"";
            for (const char c : name) text += c == '"' ? std::string("\"\"") : std::string(1, c);
            return text + '"';
        }

        // A statement about the rows of `settings`, with the keys that its last brackets are for.
        void runForKeys(SQLite::Database &db, const std::string &start, const QStringList &keys) {
            std::string places;
            for (qsizetype i = 0; i < keys.size(); ++i) places += places.empty() ? "?" : ",?";
            SQLite::Statement statement(db, start + " (" + places + ")");
            for (qsizetype i = 0; i < keys.size(); ++i) statement.bind(static_cast<int>(i + 1), keys[i].toStdString());
            statement.exec();
        }

        // The whole database as it is now, with what is still in its log.
        void copyAll(Database &data, const std::string &path) {
            using Clock = std::chrono::steady_clock;
            using namespace std::chrono_literals;
            SQLite::Database copy(path, SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
            SQLite::Backup backup(copy, data.raw());
            // While someone is writing, it does not wait but refuses at once.
            for (const auto deadline = Clock::now() + 10s;;) {
                int result;
                {
                    const std::lock_guard hold(data.WriteMutex());
                    result = backup.executeStep(-1);
                }
                if (result == SQLITE_DONE) return;
                if ((result != SQLITE_BUSY && result != SQLITE_LOCKED) || Clock::now() >= deadline)
                    throw SQLite::Exception(sqlite3_errstr(result), result);
                std::this_thread::sleep_for(30ms);
            }
        }

        // The copy next to the program's own database, for as long as this lives.
        class Attached {
        public:
            Attached(SQLite::Database &database, const std::string &path) : db(database) {
                SQLite::Statement attach(db, "ATTACH DATABASE ? AS bak");
                attach.bind(1, path);
                attach.exec();
                // Tables are replaced one after another. This has no effect inside a transaction.
                run("PRAGMA foreign_keys = OFF");
            }

            ~Attached() {
                run("PRAGMA foreign_keys = ON");
                run("DETACH DATABASE bak");
            }

            Q_DISABLE_COPY_MOVE(Attached)

        private:
            SQLite::Database &db;

            void run(const char *sql) const {
                if (const int result = db.tryExec(sql); result != SQLITE_OK)
                    LOG_WARN(u"restoring a backup: %1: %2"_s.arg(QLatin1StringView(sql), QLatin1StringView(sqlite3_errstr(result))));
            }
        };

        class Restoring {
        public:
            Restoring(SQLite::Database &database, const BackupParts &chosen, const QStringList &keptSettings)
                : db(database), parts(chosen), kept(keptSettings) {}

            int run() {
                const bool servers = replaces(parts.profiles, "profiles");
                const bool groups = replaces(parts.profiles, "groups");
                const bool routes = replaces(parts.routes, "route_profiles");
                const bool settings = replaces(parts.settings, "settings");
                // An id means a row of the same database. Where the rows stay, so does the id.
                if (!servers) kept << u"remember_id"_s;
                if (!groups) kept << u"current_group"_s;
                if (!routes) kept << u"current_route_id"_s;

                for (const auto &[part, tables] : Contents)
                    if (parts.*part)
                        for (const auto &table : tables) replaceRows(table);
                // Settings older than the marks have not been through any of the changes that the marks tell about.
                if (parts.settings && columnsOf(db, "bak", "markers").empty()) db.exec("DELETE FROM main.markers");

                const auto stale = [&](bool replaced, const QString &key) { return replaced && (!settings || kept.contains(key)); };
                if (settingId("remember_id").value_or(-1) >= 0)
                    settle("remember_id", "profiles", stale(servers, u"remember_id"_s), "SELECT " + std::to_string(NoProfileId));
                settle("current_group", "groups", stale(groups, u"current_group"_s),
                       "SELECT g.id FROM main.groups g LEFT JOIN main.groups_order o ON o.group_id = g.id "
                       "ORDER BY o.group_id IS NULL, o.display_order, g.id LIMIT 1");
                settle("current_route_id", "route_profiles", stale(routes, u"current_route_id"_s),
                       "SELECT id FROM main.route_profiles ORDER BY id LIMIT 1");

                // Subscriptions and routing name each other. When only one of them comes back, the names mean something else.
                if (groups != routes) {
                    db.exec("UPDATE main.groups SET route_id = -1");
                    db.exec("UPDATE main.route_profiles SET source_gid = -1");
                }

                const auto savedCounters = columnsOf(db, "bak", "entity_ids");
                for (const auto &[part, counter, table] : Counters) {
                    if (!(parts.*part)) continue;
                    auto last = counter + ", (SELECT COALESCE(MAX(id), 0) FROM main." + table + ")";
                    if (has(savedCounters, counter)) last += ", (SELECT COALESCE(MAX(" + counter + "), 0) FROM bak.entity_ids)";
                    db.exec("UPDATE main.entity_ids SET " + counter + " = MAX(" + last + ")");
                }
                return leftOut;
            }

        private:
            SQLite::Database &db;
            const BackupParts &parts;
            QStringList kept;
            int leftOut = 0;

            bool replaces(bool part, const std::string &table) const {
                return part && !columnsOf(db, "main", table).empty() && !columnsOf(db, "bak", table).empty();
            }

            void replaceRows(const std::string &table) {
                const auto here = columnsOf(db, "main", table);
                const auto there = columnsOf(db, "bak", table);
                std::string into, from;
                for (const auto &name : here) {
                    if (!has(there, name)) continue;
                    const char *comma = into.empty() ? "" : ", ";
                    into += comma + quoted(name);
                    // Rules are numbered without gaps, and some may be missing now.
                    from += comma + (name == "rule_order" ? "ROW_NUMBER() OVER (PARTITION BY route_profile_id ORDER BY rule_order) - 1"
                                                          : quoted(name));
                }
                if (into.empty()) return;

                // A rule with a condition that is not known here would catch more without it, so it does not come at all.
                std::string unknown;
                if (table == "route_rules")
                    for (const auto &name : there)
                        if (!has(here, name))
                            unknown += (unknown.empty() ? "" : " OR ") + ("COALESCE(" + quoted(name) + ", '') NOT IN ('', '[]', 0, '0')");
                if (!unknown.empty()) leftOut += db.execAndGet("SELECT COUNT(*) FROM bak." + table + " WHERE " + unknown).getInt();

                const auto copy = "INSERT INTO main." + table + " (" + into + ") SELECT " + from + " FROM bak." + table;
                if (table == "settings" && !kept.isEmpty()) {
                    runForKeys(db, "DELETE FROM main.settings WHERE key NOT IN", kept);
                    runForKeys(db, copy + " WHERE key NOT IN", kept);
                    return;
                }
                db.exec("DELETE FROM main." + table);
                db.exec(copy + (unknown.empty() ? "" : " WHERE NOT (" + unknown + ")"));
            }

            std::optional<int> settingId(const std::string &key) const {
                SQLite::Statement row(db, "SELECT value FROM main.settings WHERE key = ?");
                row.bind(1, key);
                if (!row.executeStep()) return std::nullopt;
                return TextOf(row, 0).toInt();
            }

            // A setting that names a row which is not there, or not the one that was meant, gets the id that `other` finds.
            // The same goes for a setting that is missing: the program's default need not exist.
            void settle(const std::string &key, const std::string &table, bool stale, const std::string &other) {
                const auto id = settingId(key);
                if (id && !stale) {
                    SQLite::Statement row(db, "SELECT 1 FROM main." + table + " WHERE id = ?");
                    row.bind(1, *id);
                    if (row.executeStep()) return;
                }
                SQLite::Statement found(db, other);
                if (!found.executeStep()) return;
                SQLite::Statement save(db, "INSERT OR REPLACE INTO main.settings (key, value) VALUES (?, ?)");
                save.bind(1, key);
                save.bind(2, std::to_string(found.getColumn(0).getInt()));
                save.exec();
            }
        };
    }

    void SaveParts(Database &data, const std::string &path, const BackupParts &parts, const QStringList &withoutSettings) {
        copyAll(data, path);
        SQLite::Database copy(path, SQLite::OPEN_READWRITE);
        copy.exec("PRAGMA secure_delete = ON"); // what is deleted must not stay readable in the free pages
        for (const auto &[part, tables] : Contents) {
            if (parts.*part) continue;
            for (const auto &table : tables)
                if (!columnsOf(copy, "main", table).empty()) copy.exec("DELETE FROM " + table);
        }
        if (!withoutSettings.isEmpty()) runForKeys(copy, "DELETE FROM settings WHERE key IN", withoutSettings);
        copy.tryExec("VACUUM"); // only makes the file smaller
    }

    int RestoreParts(Database &data, const std::string &path, const BackupParts &parts, const QStringList &keptSettings) {
        if (!parts.anyDb()) return 0;
        int leftOut = 0;
        {
            const std::lock_guard hold(data.WriteMutex());
            const Attached copy(data.raw(), path);
            SQLite::Transaction changes(data.raw(), SQLite::TransactionBehavior::IMMEDIATE);
            leftOut = Restoring(data.raw(), parts, keptSettings).run();
            changes.commit();
        }
        data.checkpoint();
        return leftOut;
    }
}
