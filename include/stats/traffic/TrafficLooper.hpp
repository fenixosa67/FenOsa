// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/ConfigBuild.h"
#include "include/stats/StatsSink.hpp"

#include <QList>
#include <QMutex>

#include <atomic>
#include <deque>
#include <memory>
#include <string>

namespace Stats {
    // Rates over the last few looks at the core, as those of a single one jump about.
    class RateWindow {
    public:
        struct Bytes {
            qint64 proxyDown = 0, proxyUp = 0, directDown = 0, directUp = 0;
        };
        void add(qint64 durationMs, const Bytes &bytes);
        void clear() { looks.clear(); }
        // All 0 while there is nothing to go by.
        [[nodiscard]] TrafficSample rates() const;

    private:
        struct Look {
            qint64 durationMs;
            Bytes bytes;
        };
        std::deque<Look> looks;
    };

    // Asks the core twice a second for what has gone through the running profile, adds it to the counters of the profiles and to
    // the history, and tells the sink how fast it is.
    class TrafficLooper {
    public:
        // On a thread of its own; does not return.
        void Loop();

        // A run of a profile: `chains` say which of the core's tags belongs to which profiles. Both can wait for
        // the core. EndRun() counts what has gone through since the last look, and saves the counters.
        void BeginRun(const QList<Configs::TrafficChainGroup> &chains);
        void EndRun();

    private:
        struct Chain {
            std::string tag;
            QList<std::shared_ptr<Configs::Profile>> profiles;
            bool unsaved = false;
        };

        void look(); // with the mutex
        void save();
        static void rememberNames(const QList<Chain> &chains);

        std::atomic<bool> running{false};

        QMutex mutex; // for the rest; also held while the core is asked, so that no traffic goes to the chains of another run
        QList<Chain> chains;
        RateWindow window;
        qint64 lastLookMs = 0;
    };

    extern TrafficLooper *trafficLooper;
}
