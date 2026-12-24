// FenOsa · 2026-12-23 · GPL-3.0
#include "include/stats/traffic/TrafficStatsManager.hpp"

#include "include/base/Threads.h"
#include "include/database/DatabaseManager.h"
#include "include/database/SettingsRepo.h"

#include <QDateTime>
#include <QMutexLocker>
#include <QThread>

#include <algorithm>
#include <utility>

namespace Stats {
    namespace {
        constexpr qint64 minuteSecs = 60;
        constexpr qint64 daySecs = 24 * 60 * minuteSecs;
        constexpr qint64 minutesKeepSecs = 2 * daySecs; // how long hours are kept is a setting, this is not
        constexpr unsigned long tidyPauseMs = 10 * 60 * 1000;

        // Null while the history is switched off.
        Configs::TrafficStatsRepo *historyStore() {
            const auto &data = Configs::dataManager;
            if (!data || !data->settingsRepo || data->settingsRepo->disable_traffic_aggregation) return nullptr;
            return data->trafficStatsRepo.get();
        }
    }

    TrafficStatsManager *trafficStatsManager = new TrafficStatsManager;

    // ---- Collecting ----

    TrafficStatsManager::Minute TrafficStatsManager::turnMinute() {
        const auto now = QDateTime::currentSecsSinceEpoch() / minuteSecs * minuteSecs;
        if (minute.start == now) return {};
        return std::exchange(minute, Minute{.start = now});
    }

    void TrafficStatsManager::write(const Minute &over) {
        auto *store = historyStore();
        if (store == nullptr) return;
        if (!over.profiles.isEmpty()) store->UpsertConfigMinuteBatch(over.profiles.values());
        if (!over.applications.isEmpty()) store->UpsertAppMinuteBatch(over.applications.values());
    }

    void TrafficStatsManager::AddConfigDelta(int profileId, qint64 up, qint64 down) {
        if (historyStore() == nullptr || (up == 0 && down == 0)) return;
        Minute over;
        {
            const QMutexLocker locker(&mutex);
            over = turnMinute();
            auto &row = minute.profiles[profileId];
            row.bucket_start = minute.start;
            row.profile_id = profileId;
            row.up += up;
            row.down += down;
        }
        write(over);
    }

    void TrafficStatsManager::AddAppDelta(const QString &processName, const QString &path, qint64 up, qint64 down, bool direct) {
        auto *store = historyStore();
        if (store == nullptr || processName.isEmpty() || (up == 0 && down == 0)) return;
        Minute over;
        bool moved = false;
        {
            const QMutexLocker locker(&mutex);
            over = turnMinute();
            auto &row = minute.applications[processName];
            row.bucket_start = minute.start;
            row.process_name = processName;
            (direct ? row.direct_up : row.proxy_up) += up;
            (direct ? row.direct_down : row.proxy_down) += down;
            moved = !path.isEmpty() && std::exchange(knownPaths[processName], path) != path;
        }
        write(over);
        if (moved) store->UpsertAppMeta(processName, path, QDateTime::currentSecsSinceEpoch());
    }

    void TrafficStatsManager::Flush() {
        if (historyStore() == nullptr) return;
        Minute unfinished;
        {
            const QMutexLocker locker(&mutex);
            unfinished = std::exchange(minute, {}); // what comes later in this minute is added to it in the database
        }
        write(unfinished);
    }

    // ---- Names ----

    void TrafficStatsManager::SnapshotConfigMeta(int profileId, const QString &name, const QString &groupName, const QString &type,
                                                 const QString &serverAddress) {
        auto *store = historyStore();
        if (store == nullptr || (profileId < 0 && profileId != DIRECT_STAT_PROFILE_ID)) return;
        const auto now = QDateTime::currentSecsSinceEpoch();
        store->UpsertConfigMeta({.profile_id = profileId,
                                 .name = name,
                                 .group_name = groupName,
                                 .type = type,
                                 .server_address = serverAddress,
                                 .first_seen = now,
                                 .last_seen = now});
    }

    void TrafficStatsManager::EnsureDirectMeta() {
        SnapshotConfigMeta(DIRECT_STAT_PROFILE_ID, QStringLiteral("Direct"), QStringLiteral(""), QStringLiteral("direct"), QStringLiteral(""));
    }

    // ---- Tidying up ----

    void TrafficStatsManager::Init() {
        if (tidying.exchange(true)) return;
        // At once the first time, as minutes may have grown old while the program was not running.
        runOnNewThread([] {
            while (true) {
                tidyUp();
                QThread::msleep(tidyPauseMs);
            }
        });
    }

    void TrafficStatsManager::tidyUp() {
        auto *store = historyStore();
        if (store == nullptr) return;
        const auto now = QDateTime::currentSecsSinceEpoch();
        const auto keepDays = std::max(1, static_cast<int>(Configs::dataManager->settingsRepo->traffic_stats_retention_days));
        store->RollupMinuteToHour(now - minutesKeepSecs);
        store->PruneHour(now - keepDays * daySecs);
    }
}
