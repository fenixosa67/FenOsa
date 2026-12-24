// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/Profile.h"
#include "include/engine/FrontEnd.h"
#include "include/engine/tests/TestTypes.h"

#include <atomic>

namespace Engine {
    namespace Measuring {
        class TestPasses;
        class TestSession;
    }

    // Measures profiles: latency, exit address and speed. The results go into the profiles, and to the observer meanwhile.
    // One order at a time; every one works on threads of its own.
    class TestRunner {
    public:
        // Any thread; the running profile, or null.
        using RunningSnapshot = std::function<std::shared_ptr<Configs::Profile>()>;
        // Any thread. All results are in the profiles and saved by then.
        using Finished = std::function<void()>;

        TestRunner(const PolicyRef &policy, const ObserverRef &observer, RunningSnapshot runningSnapshot);
        ~TestRunner();
        Q_DISABLE_COPY_MOVE(TestRunner)

        // Whether the tests have begun. `onFinished` is called in any case; when they have not, before this returns.
        // interactive: a person asked for it, and may be asked something in turn.
        bool runUrlTests(const QList<int> &profileIDs, const Finished &onFinished = {}, bool interactive = true, const ResultHook &onResult = {});
        bool runIpTests(const QList<int> &profileIDs, const Finished &onFinished = {}, bool interactive = true);
        // testCurrent: the connection that is up, whatever profiles are given.
        bool runSpeedTests(const QList<int> &profileIDs, bool testCurrent = false, const Finished &onFinished = {}, bool interactive = true,
                           const ResultHook &onResult = {});

        // Any thread, and at once. These wait until the tests that run now are over.
        void queueUrlTests(const QList<int> &profileIDs, const Finished &onFinished, bool interactive = true);
        void queueIpTests(const QList<int> &profileIDs, const Finished &onFinished, bool interactive = true);

        void stop();
        // Since the last tests began; also after they have ended.
        [[nodiscard]] bool stopRequested() const;
        [[nodiscard]] bool isRunning() const;
        [[nodiscard]] bool isTestingCurrent() const { return speedOfRunning; }

    private:
        struct Order {
            Finished onFinished;
            bool interactive = true;
            bool waits = false; // for its turn
            bool speedOfRunning = false;
        };
        using Afterwards = std::function<void()>;

        // `measure` is called on the thread of the tests. It returns what there is to do when others may already test again.
        bool carryOut(const Order &order, const std::function<Afterwards()> &measure);
        static bool refuse(const Order &order);
        void reportBusy(bool interactive) const;

        bool testUrls(const QList<int> &requested, const Order &order, const ResultHook &onResult);
        bool lookUpExits(const QList<int> &requested, const Order &order);

        // Shared with polls that may outlive this.
        const std::shared_ptr<Measuring::TestSession> session;
        const std::unique_ptr<Measuring::TestPasses> passes;
        std::atomic<bool> speedOfRunning{false};
    };
}
