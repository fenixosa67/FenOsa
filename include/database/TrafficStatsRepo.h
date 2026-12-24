// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/Database.h"

#include <QList>
#include <QString>

#include <atomic>
#include <functional>
#include <mutex>
#include <string>

namespace Configs {
    // Traffic of one minute: all times here are Unix seconds, and `bucket_start` is the first one of the minute, hour or longer time.
    struct ConfigTrafficRow {
        qint64 bucket_start = 0;
        int profile_id = 0;
        qint64 up = 0;
        qint64 down = 0;
    };

    struct AppTrafficRow {
        qint64 bucket_start = 0;
        QString process_name;
        qint64 proxy_up = 0;
        qint64 proxy_down = 0;
        qint64 direct_up = 0;
        qint64 direct_down = 0;
    };

    // Early versions did not tell the two ways of an application's traffic apart; what they wrote counts only among All.
    enum class AppRoute { All, Proxy, Direct };

    struct ConfigUsage {
        int profile_id = 0;
        qint64 up = 0;
        qint64 down = 0;
    };

    struct AppUsage {
        QString process_name;
        qint64 up = 0;
        qint64 down = 0;
    };

    struct TrafficSeriesPoint {
        qint64 bucket_start = 0;
        qint64 up = 0;
        qint64 down = 0;
    };

    // What the statistics still tell about a profile that was deleted, or an application that is not running.
    struct ConfigMetaRow {
        int profile_id = 0;
        QString name;
        QString group_name;
        QString type;
        QString server_address;
        qint64 first_seen = 0;
        qint64 last_seen = 0;
    };

    struct AppMetaRow {
        QString process_name;
        QString last_path;
        qint64 first_seen = 0;
        qint64 last_seen = 0;
    };

    // The traffic of profiles and applications over time: by the minute at first, by the hour later on. Any thread may call this.
    // Statistics are not worth a stream of complaints, so when their file is broken or keeps failing they pause until the next start.
    class TrafficStatsRepo {
    public:
        explicit TrafficStatsRepo(Database &database);

        [[nodiscard]] bool Disabled() const { return paused.load(); }

        // These add to what the minute has already.
        void UpsertConfigMinuteBatch(const QList<ConfigTrafficRow> &rows);
        void UpsertAppMinuteBatch(const QList<AppTrafficRow> &rows);
        // `first_seen` counts only the first time.
        void UpsertConfigMeta(const ConfigMetaRow &meta);
        void UpsertAppMeta(const QString &processName, const QString &lastPath, qint64 now);

        void RollupMinuteToHour(qint64 olderThan);
        void PruneHour(qint64 olderThan);

        // From the first second up to the second one, which does not count.
        QList<ConfigUsage> QueryConfigUsage(qint64 from, qint64 to);
        QList<AppUsage> QueryAppUsage(qint64 from, qint64 to, AppRoute route = AppRoute::All);
        // All profiles or applications together, in steps of `step` seconds; steps without traffic are left out. `utcOffset`, in
        // seconds to the east, makes days begin at the local midnight.
        QList<TrafficSeriesPoint> QueryConfigSeries(qint64 from, qint64 to, qint64 step, qint64 utcOffset);
        QList<ConfigMetaRow> GetAllConfigMeta();
        QList<AppMetaRow> GetAllAppMeta();

    private:
        Database &db;
        std::mutex lock;
        int failures = 0; // in a row
        std::atomic<bool> paused{false};

        void guarded(const char *what, const std::function<void()> &work);
        void write(const char *what, const std::function<void()> &work); // all or nothing
        void read(const char *what, const std::string &sql, std::initializer_list<qint64> times, const std::function<void(SQLite::Statement &row)> &row);
        QList<TrafficSeriesPoint> series(const std::string &source, qint64 from, qint64 to, qint64 step, qint64 utcOffset);
        void pause(const char *what, const DbError &error);
    };
}
