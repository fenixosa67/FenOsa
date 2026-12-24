// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/tests/TestTarget.h"

#include <QHash>
#include <QMutex>
#include <QSet>

#include <atomic>
#include <memory>

namespace libcore { struct SpeedTestResult; }

namespace Engine::Measuring {
    class TestSession;

    // What one speed test has shown and counted so far. Shared, as its last poll may outlive it.
    class SpeedMeter : public std::enable_shared_from_this<SpeedMeter> {
    public:
        SpeedMeter(std::shared_ptr<TestSession> session, TestTarget target);

        // Asks the core how far it is, counts that, and shows it in place of the last result of the profile.
        void look();
        // The test has ended: nothing more is asked or shown. A look() that has its answer by now still counts the traffic,
        // as there may be no result that has it.
        void close();

        // The core's own counters do not see this traffic. The result has all of it, so nothing is counted after this.
        void countResult(const std::shared_ptr<Configs::Profile> &profile, const libcore::SpeedTestResult &result);

        // Gives the profiles without a new result their last one back.
        void restoreAllBut(const QSet<int> &measured);

    private:
        struct Bytes {
            qint64 up = 0;
            qint64 down = 0;
        };
        struct Speeds {
            QString down;
            QString up;
        };

        void add(const std::shared_ptr<Configs::Profile> &profile, const libcore::SpeedTestResult &sample); // with the lock
        void show(const std::shared_ptr<Configs::Profile> &profile, const libcore::SpeedTestResult &sample);

        const std::shared_ptr<TestSession> session;
        const TestTarget target;

        std::atomic<bool> closed{false};
        QMutex mutex;
        bool complete = false;
        QHash<QString, Bytes> counted; // by outbound

        QHash<int, Speeds> lastResults; // main thread; of the profiles that show the speed so far
    };
}
