// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/tests/TestRunner.h"

#include "include/api/RPC.h"
#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EnginePolicy.h"
#include "include/engine/EngineText.h"
#include "include/engine/tests/TestObserver.h"
#include "include/engine/tests/TestPasses.h"
#include "include/engine/tests/TestSession.h"
#include "include/engine/tests/UrlTestCleanup.h"

#include <QCoreApplication>
#include <QThread>

#include <utility>

namespace Engine {
    using Measuring::TestPasses;
    using Measuring::TestSession;

    namespace {
        // A selector has no latency of its own; its members are tested as such.
        QList<int> testableOf(QList<int> ids) {
            const auto selectors = Configs::dataManager->profilesRepo->GetProfileIdsByType("autoselector");
            const QSet<int> skipped(selectors.cbegin(), selectors.cend());
            ids.removeIf([&skipped](int id) { return skipped.contains(id); });
            return ids;
        }
    }

    TestRunner::TestRunner(const PolicyRef &policy, const ObserverRef &observer, RunningSnapshot runningSnapshot)
        : session(std::make_shared<TestSession>(policy, observer, std::move(runningSnapshot))),
          passes(std::make_unique<TestPasses>(session)) {}

    TestRunner::~TestRunner() = default;

    // ---- An order ----

    bool TestRunner::carryOut(const Order &order, const std::function<Afterwards()> &measure) {
        if (!session->begin(order.interactive, order.waits ? TestSession::IfBusy::Wait : TestSession::IfBusy::Refuse)) {
            reportBusy(order.interactive);
            return refuse(order);
        }
        speedOfRunning = order.speedOfRunning;
        session->work([this, order, measure] {
            const auto afterwards = measure();
            session->view()->testEnded();
            session->end();
            if (order.onFinished) order.onFinished();
            afterwards();
        });
        return true;
    }

    bool TestRunner::refuse(const Order &order) {
        if (order.onFinished) order.onFinished();
        return false;
    }

    void TestRunner::reportBusy(bool interactive) const {
        const auto text = EngineText::tr("Another test is still running. Wait for it to finish, or stop it first.");
        // The auto selector asks from another thread, where there can be no dialog.
        const bool canAsk = QThread::currentThread() == QCoreApplication::instance()->thread();
        if (interactive && canAsk) session->policy()->testSessionBusy(text);
        else LogForUser(text);
    }

    void TestRunner::stop() {
        session->stop();
        bool ok = false;
        API::defaultClient->StopTests(&ok);
        if (!ok) LogForUser(EngineText::tr("Failed to stop tests"));
    }

    bool TestRunner::stopRequested() const {
        return session->stopping();
    }

    bool TestRunner::isRunning() const {
        return session->busy();
    }

    // ---- Latency and exit address ----

    bool TestRunner::testUrls(const QList<int> &requested, const Order &order, const ResultHook &onResult) {
        const auto ids = testableOf(requested);
        if (ids.isEmpty()) return refuse(order);
        return carryOut(order, [this, ids, onResult]() -> Afterwards {
            const auto pass = passes->urls(ids, onResult);
            session->settle();
            // Only now, so that the rows stay where they are while the results come in.
            Configs::RepositionLater(pass.tested, Configs::SortInput::TestResult);
            // With a hook it is a selector that ranks its members, and those stay.
            const bool clears = !onResult && !session->stopping();
            return [clearable = clears ? Measuring::InAutoClearedGroups(pass.tested) : QList<int>{}, offline = pass.offline] {
                Measuring::CleanUpAfterUrlTest(clearable, offline);
                LogForUser(EngineText::tr("URL test finished!"));
            };
        });
    }

    bool TestRunner::lookUpExits(const QList<int> &requested, const Order &order) {
        const auto ids = testableOf(requested);
        if (ids.isEmpty()) return refuse(order);
        return carryOut(order, [this, ids]() -> Afterwards {
            const auto tested = passes->exits(ids);
            session->settle();
            Configs::RepositionLater(tested, Configs::SortInput::TestResult);
            return [] { LogForUser(EngineText::tr("Exit IP test finished!")); };
        });
    }

    bool TestRunner::runUrlTests(const QList<int> &profileIDs, const Finished &onFinished, bool interactive, const ResultHook &onResult) {
        return testUrls(profileIDs, {.onFinished = onFinished, .interactive = interactive}, onResult);
    }

    bool TestRunner::runIpTests(const QList<int> &profileIDs, const Finished &onFinished, bool interactive) {
        return lookUpExits(profileIDs, {.onFinished = onFinished, .interactive = interactive});
    }

    void TestRunner::queueUrlTests(const QList<int> &profileIDs, const Finished &onFinished, bool interactive) {
        const Order order{.onFinished = onFinished, .interactive = interactive, .waits = true};
        runOnNewThread([this, profileIDs, order] { testUrls(profileIDs, order, {}); });
    }

    void TestRunner::queueIpTests(const QList<int> &profileIDs, const Finished &onFinished, bool interactive) {
        const Order order{.onFinished = onFinished, .interactive = interactive, .waits = true};
        runOnNewThread([this, profileIDs, order] { lookUpExits(profileIDs, order); });
    }

    // ---- Speed ----

    bool TestRunner::runSpeedTests(const QList<int> &profileIDs, bool testCurrent, const Finished &onFinished, bool interactive,
                                   const ResultHook &onResult) {
        const Order order{.onFinished = onFinished, .interactive = interactive, .speedOfRunning = testCurrent};
        // A selector that is running has the speed of whichever member it uses.
        const auto ids = testCurrent ? profileIDs : testableOf(profileIDs);
        if (ids.isEmpty() && !testCurrent) return refuse(order);
        return carryOut(order, [this, ids, testCurrent, onResult]() -> Afterwards {
            const auto tested = testCurrent ? passes->runningSpeed(onResult) : passes->speeds(ids, onResult);
            speedOfRunning = false;
            session->settle();
            Configs::RepositionLater(tested, Configs::SortInput::TestResult);
            Configs::RepositionLater(tested, Configs::SortInput::Traffic); // the test itself has caused some
            return [view = session->view(), ids] {
                runOnUiThread([view, ids] {
                    view->testedProfilesChanged(ids);
                    LogForUser(EngineText::tr("Speed test finished!"));
                });
            };
        });
    }
}
