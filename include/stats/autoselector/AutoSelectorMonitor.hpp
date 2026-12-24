// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/ConfigBuild.h"

#include <QHash>
#include <QList>
#include <QMutex>
#include <QObject>
#include <QString>

#include <optional>
#include <utility>

namespace Stats {
    // Decides when a pool of servers is worth building anew: when none of them has worked for a while. Each time that did not
    // help, the next one is allowed after twice the time.
    class PoolExhaustion {
    public:
        // One look at the pool. `failing`: every server was tried and none can be used. Returns whether to act now.
        bool look(bool failing, bool anyUsable, qint64 nowMs);
        // A pool was built; it gets its own time to find a server, but the waiting between two of them goes on.
        void newPool() { failingSinceMs.reset(); }

    private:
        std::optional<qint64> failingSinceMs;
        std::optional<qint64> lastActedMs;
        qint64 pauseMs = 0;
    };

    // Watches the auto selector of the running profile: saves what its checks say about the servers, and reports when the whole
    // pool has failed.
    class AutoSelectorMonitor : public QObject {
        Q_OBJECT

    public:
        // On a thread of its own; does not return.
        void Loop();

        // A run of a profile, any thread. Without an auto selector in it there is nothing to watch.
        void SetBuild(const QList<Configs::AutoSelectorBuildInfo> &selectors);
        // Saves the last results before it forgets the run.
        void Clear();

    signals:
        // From the loop's thread. The number is that of the auto selector's profile.
        void poolExhausted(int profileID);

    private:
        struct Pool {
            int run = 0; // tells one SetBuild() from the next
            bool watched = false;
            QString tag;
            int profileId = -1;
            // The servers are reached through others, so a result says little about the server itself.
            bool upstream = false;
            QHash<QString, int> profilesByTag;
            // Measured latencies with the ids of their profiles, as the core last had them.
            QList<std::pair<int, int>> latencies;
            bool conclusive = false; // they say something about the servers
        };

        void look();
        void saveLatencies();
        [[nodiscard]] static bool hasNetwork();

        QMutex mutex;
        Pool pool;
        PoolExhaustion exhaustion;
        qint64 lastSaveMs = 0;
    };

    extern AutoSelectorMonitor *autoSelectorMonitor;
}
