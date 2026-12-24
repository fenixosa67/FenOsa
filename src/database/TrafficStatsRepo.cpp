// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/TrafficStatsRepo.h"

#include "include/base/Log.h"
#include "include/base/Notice.h"

#include <QFile>
#include <QObject>

namespace Configs {
    namespace {
        constexpr int FailuresToPause = 5;
        constexpr const char *Count = "INTEGER NOT NULL DEFAULT 0";

        // Traffic is kept in two tables of the same shape, <name>_minute and <name>_hour, with one row for each time and `key`.
        struct TrafficTables {
            std::string name;
            std::string key;
            std::vector<std::string> counters;

            [[nodiscard]] std::string columns() const { return listed("bucket_start, " + key, ", ", ""); }

            // The start of a statement that inserts rows, and its end, by which rows that exist already grow instead.
            [[nodiscard]] std::string insertInto(const std::string &tier) const { return "INSERT INTO " + name + tier + " (" + columns() + ") "; }
            [[nodiscard]] std::string addToExisting() const {
                std::string sums;
                for (const auto &counter : counters) sums += (sums.empty() ? "" : ", ") + counter + " = " + counter + " + excluded." + counter;
                return " ON CONFLICT(bucket_start, " + key + ") DO UPDATE SET " + sums;
            }

            [[nodiscard]] std::string addRow() const {
                std::string places = "?, ?";
                for (std::size_t i = 0; i < counters.size(); ++i) places += ", ?";
                return insertInto("_minute") + "VALUES (" + places + ")" + addToExisting();
            }
            [[nodiscard]] std::string addHours() const {
                return insertInto("_hour") + "SELECT (bucket_start / 3600) * 3600 AS hour, " + listed(key, ", SUM(", ")") + " FROM " + name
                       + "_minute WHERE bucket_start < ? GROUP BY hour, " + key + addToExisting();
            }

            // Both tables between the times ?1 and ?2, as a source of `up` and `down`.
            [[nodiscard]] std::string between(const std::string &up = "up", const std::string &down = "down") const {
                const auto part = [&](const char *tier) {
                    return "SELECT bucket_start, " + key + ", " + up + " AS up, " + down + " AS down FROM " + name + tier
                           + " WHERE bucket_start >= ?1 AND bucket_start < ?2";
                };
                return "(" + part("_minute") + " UNION ALL " + part("_hour") + ")";
            }

        private:
            [[nodiscard]] std::string listed(std::string text, const char *before, const char *after) const {
                for (const auto &counter : counters) text += before + counter + after;
                return text;
            }
        };

        // Not constants of the file: they are used while it is not sure that all of them are made.
        const TrafficTables &configTraffic() {
            static const TrafficTables tables{"config_traffic", "profile_id", {"up", "down"}};
            return tables;
        }

        const TrafficTables &appTraffic() {
            static const TrafficTables tables{"app_traffic", "process_name", {"up", "down", "proxy_up", "proxy_down", "direct_up", "direct_down"}};
            return tables;
        }

        std::string appTrafficBetween(AppRoute route) {
            if (route == AppRoute::Proxy) return appTraffic().between("proxy_up", "proxy_down");
            if (route == AppRoute::Direct) return appTraffic().between("direct_up", "direct_down");
            return appTraffic().between();
        }
    }

    TrafficStatsRepo::TrafficStatsRepo(Database &database) : db(database) {
        for (const std::string tier : {"_minute", "_hour"}) {
            db.ensureTable("config_traffic" + tier, {{"bucket_start", "INTEGER NOT NULL"}, {"profile_id", "INTEGER NOT NULL"}, {"up", Count}, {"down", Count}},
                           "PRIMARY KEY (bucket_start, profile_id)");
            db.ensureTable("app_traffic" + tier, {{"bucket_start", "INTEGER NOT NULL"}, {"process_name", "TEXT NOT NULL"}, {"up", Count}, {"down", Count},
                                                  {"proxy_up", Count}, {"proxy_down", Count}, {"direct_up", Count}, {"direct_down", Count}},
                           "PRIMARY KEY (bucket_start, process_name)");
        }
        db.ensureTable("config_meta", {{"profile_id", "INTEGER PRIMARY KEY"}, {"name", "TEXT"}, {"group_name", "TEXT"}, {"type", "TEXT"},
                                       {"server_address", "TEXT"}, {"first_seen", Count}, {"last_seen", Count}});
        db.ensureTable("app_meta", {{"process_name", "TEXT PRIMARY KEY"}, {"last_path", "TEXT"}, {"first_seen", Count}, {"last_seen", Count}});
    }

    void TrafficStatsRepo::guarded(const char *what, const std::function<void()> &work) {
        if (paused) return;
        DbError error;
        bool last = false;
        {
            const std::lock_guard hold(lock);
            try {
                work();
                failures = 0;
                return;
            } catch (const std::exception &e) {
                error = DescribeDbError(e);
                last = ++failures >= FailuresToPause || IsFatalDbError(error);
            }
        }
        // Without the lock: a notice may show a window, whose event loop can come here again.
        NotifyError(what, error);
        if (last) pause(what, error);
    }

    void TrafficStatsRepo::write(const char *what, const std::function<void()> &work) {
        guarded(what, [&] {
            const std::lock_guard hold(db.WriteMutex());
            SQLite::Transaction changes(db.raw(), SQLite::TransactionBehavior::IMMEDIATE);
            work();
            changes.commit();
        });
    }

    void TrafficStatsRepo::read(const char *what, const std::string &sql, std::initializer_list<qint64> times,
                                const std::function<void(SQLite::Statement &row)> &row) {
        guarded(what, [&] {
            const auto rows = db.queryThrow(sql);
            int place = 0;
            for (const qint64 time : times) rows->bind(++place, static_cast<std::int64_t>(time));
            while (rows->executeStep()) row(*rows);
        });
    }

    void TrafficStatsRepo::pause(const char *what, const DbError &error) {
        if (paused.exchange(true)) return;
        const auto reason = QString::fromStdString(error.what);
        const bool broken = IsFatalDbError(error);
        if (broken) {
            QFile marker(QString::fromStdString(DbRebuildMarkerPath(db.Path())));
            if (!marker.open(QIODevice::WriteOnly) || marker.write(reason.toUtf8()) < 0) LOG_WARN(QStringLiteral("could not write %1").arg(marker.fileName()));
        }
        LOG_ERROR(QStringLiteral("traffic statistics paused for this session after %1 failed: %2%3")
                      .arg(QString::fromUtf8(what), reason, broken ? QStringLiteral("; the database will be rebuilt at the next start") : QString()));
        const auto text = broken ? QObject::tr("The statistics database is unusable (%1). Statistics are paused for this session and the file will be rebuilt when FenOsa restarts.")
                                 : QObject::tr("Writing statistics keeps failing (%1). Statistics are paused until FenOsa restarts.");
        PostNotice({NoticeLevel::Warning, QObject::tr("Traffic statistics paused"), text.arg(reason)});
    }

    void TrafficStatsRepo::UpsertConfigMinuteBatch(const QList<ConfigTrafficRow> &rows) {
        if (rows.isEmpty()) return;
        write("traffic of profiles", [&] {
            const auto add = db.queryThrow(configTraffic().addRow());
            for (const auto &row : rows) Database::execAgain(*add, row.bucket_start, row.profile_id, row.up, row.down);
            db.countWrites(static_cast<int>(rows.size()));
        });
    }

    void TrafficStatsRepo::UpsertAppMinuteBatch(const QList<AppTrafficRow> &rows) {
        if (rows.isEmpty()) return;
        write("traffic of applications", [&] {
            const auto add = db.queryThrow(appTraffic().addRow());
            for (const auto &row : rows)
                Database::execAgain(*add, row.bucket_start, row.process_name, row.proxy_up + row.direct_up, row.proxy_down + row.direct_down,
                                    row.proxy_up, row.proxy_down, row.direct_up, row.direct_down);
            db.countWrites(static_cast<int>(rows.size()));
        });
    }

    void TrafficStatsRepo::UpsertConfigMeta(const ConfigMetaRow &meta) {
        write("profile in the statistics", [&] {
            db.execThrow("INSERT INTO config_meta (profile_id, name, group_name, type, server_address, first_seen, last_seen) VALUES (?, ?, ?, ?, ?, ?, ?) "
                         "ON CONFLICT(profile_id) DO UPDATE SET name = excluded.name, group_name = excluded.group_name, type = excluded.type, "
                         "server_address = excluded.server_address, last_seen = excluded.last_seen",
                         meta.profile_id, meta.name, meta.group_name, meta.type, meta.server_address, meta.first_seen, meta.last_seen);
        });
    }

    void TrafficStatsRepo::UpsertAppMeta(const QString &processName, const QString &lastPath, qint64 now) {
        write("application in the statistics", [&] {
            db.execThrow("INSERT INTO app_meta (process_name, last_path, first_seen, last_seen) VALUES (?, ?, ?, ?) "
                         "ON CONFLICT(process_name) DO UPDATE SET last_path = excluded.last_path, last_seen = excluded.last_seen",
                         processName, lastPath, now, now);
        });
    }

    void TrafficStatsRepo::RollupMinuteToHour(qint64 olderThan) {
        write("statistics by the hour", [&] {
            for (const auto *tables : {&configTraffic(), &appTraffic()}) {
                db.execThrow(tables->addHours(), olderThan);
                db.execThrow("DELETE FROM " + tables->name + "_minute WHERE bucket_start < ?", olderThan);
            }
        });
    }

    void TrafficStatsRepo::PruneHour(qint64 olderThan) {
        write("old statistics", [&] {
            for (const auto *tables : {&configTraffic(), &appTraffic()}) db.execThrow("DELETE FROM " + tables->name + "_hour WHERE bucket_start < ?", olderThan);
        });
    }

    QList<ConfigUsage> TrafficStatsRepo::QueryConfigUsage(qint64 from, qint64 to) {
        QList<ConfigUsage> usage;
        read("usage of profiles", "SELECT profile_id, SUM(up), SUM(down) FROM " + configTraffic().between() + " GROUP BY profile_id", {from, to},
             [&](SQLite::Statement &row) { usage.append({row.getColumn(0).getInt(), row.getColumn(1).getInt64(), row.getColumn(2).getInt64()}); });
        return usage;
    }

    QList<AppUsage> TrafficStatsRepo::QueryAppUsage(qint64 from, qint64 to, AppRoute route) {
        QList<AppUsage> usage;
        read("usage of applications", "SELECT process_name, SUM(up) AS u, SUM(down) AS d FROM " + appTrafficBetween(route) + " GROUP BY process_name HAVING u + d > 0",
             {from, to}, [&](SQLite::Statement &row) { usage.append({TextOf(row, 0), row.getColumn(1).getInt64(), row.getColumn(2).getInt64()}); });
        return usage;
    }

    QList<TrafficSeriesPoint> TrafficStatsRepo::series(const std::string &source, qint64 from, qint64 to, qint64 step, qint64 utcOffset) {
        QList<TrafficSeriesPoint> points;
        if (step <= 0) return points;
        read("traffic over time", "SELECT (bucket_start + ?3) / ?4 * ?4 - ?3 AS time, SUM(up), SUM(down) FROM " + source + " GROUP BY time ORDER BY time",
             {from, to, utcOffset, step},
             [&](SQLite::Statement &row) { points.append({row.getColumn(0).getInt64(), row.getColumn(1).getInt64(), row.getColumn(2).getInt64()}); });
        return points;
    }

    QList<TrafficSeriesPoint> TrafficStatsRepo::QueryConfigSeries(qint64 from, qint64 to, qint64 step, qint64 utcOffset) {
        return series(configTraffic().between(), from, to, step, utcOffset);
    }

    QList<ConfigMetaRow> TrafficStatsRepo::GetAllConfigMeta() {
        QList<ConfigMetaRow> all;
        read("profiles of the statistics", "SELECT profile_id, name, group_name, type, server_address, first_seen, last_seen FROM config_meta", {},
             [&](SQLite::Statement &row) {
                 all.append({row.getColumn(0).getInt(), TextOf(row, 1), TextOf(row, 2), TextOf(row, 3), TextOf(row, 4), row.getColumn(5).getInt64(),
                             row.getColumn(6).getInt64()});
             });
        return all;
    }

    QList<AppMetaRow> TrafficStatsRepo::GetAllAppMeta() {
        QList<AppMetaRow> all;
        read("applications of the statistics", "SELECT process_name, last_path, first_seen, last_seen FROM app_meta", {},
             [&](SQLite::Statement &row) { all.append({TextOf(row, 0), TextOf(row, 1), row.getColumn(2).getInt64(), row.getColumn(3).getInt64()}); });
        return all;
    }
}
