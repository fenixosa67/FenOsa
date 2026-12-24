// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/TrafficStatsRepo.h"

#include <QHash>
#include <QList>
#include <QMutex>
#include <QString>

#include <atomic>

namespace Stats {
    // Traffic past the profiles, as if it were one. No real profile has a negative number.
    constexpr int DIRECT_STAT_PROFILE_ID = -101;

    // The core does not count the traffic of a speed test for an application, so it gets one of its own.
    inline const QString SPEEDTEST_APP_NAME = QStringLiteral("Speedtest");

    // The history of the traffic: collected in memory for a minute, then written to the database, where minutes become hours
    // after two days. Any thread. Nothing happens while the user has switched the history off.
    class TrafficStatsManager {
    public:
        // Starts the tidying up of the database, which must be open. Later calls do nothing.
        void Init();

        void AddConfigDelta(int profileId, qint64 up, qint64 down);
        void AddAppDelta(const QString &processName, const QString &path, qint64 up, qint64 down, bool direct);

        // Writes the minute that is not over yet.
        void Flush();

        // What the history shows for a profile that is renamed or deleted later.
        void SnapshotConfigMeta(int profileId, const QString &name, const QString &groupName, const QString &type,
                                const QString &serverAddress);
        void EnsureDirectMeta();

    private:
        struct Minute {
            qint64 start = 0; // seconds since 1970; 0: nothing collected so far
            QHash<int, Configs::ConfigTrafficRow> profiles;
            QHash<QString, Configs::AppTrafficRow> applications;
        };

        // With the mutex: begins a new minute when it is time, and returns the one that is over.
        Minute turnMinute();
        static void write(const Minute &minute);
        static void tidyUp();

        QMutex mutex;
        Minute minute;
        QHash<QString, QString> knownPaths; // of the applications, as they are in the database
        std::atomic<bool> tidying{false};
    };

    extern TrafficStatsManager *trafficStatsManager;
}
