// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/tests/TestPasses.h"

#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineText.h"
#include "include/engine/tests/ExitLookup.h"
#include "include/engine/tests/SpeedTest.h"
#include "include/engine/tests/TestObserver.h"
#include "include/engine/tests/TestSession.h"
#include "include/engine/tests/TestTarget.h"
#include "include/engine/tests/UrlTest.h"

#include <QSemaphore>

#include <atomic>
#include <utility>

namespace Engine::Measuring {
    namespace {
        constexpr int passBatchSize = 100;
        constexpr int passBoxesAtOnce = 10;

        QList<std::shared_ptr<Configs::Profile>> loadInto(TestedProfiles &tested, const QList<int> &ids) {
            auto profiles = Configs::dataManager->profilesRepo->GetProfileBatch(ids);
            for (const auto &profile : std::as_const(profiles)) tested[profile->gid] << profile->id;
            return profiles;
        }
    }

    TestPasses::TestPasses(std::shared_ptr<TestSession> session) : session(std::move(session)) {
        pool.setMaxThreadCount(passBoxesAtOnce);
    }

    TestPasses::UrlPass TestPasses::urls(const QList<int> &ids, const ResultHook &onResult) {
        session->view()->testPassStarted(TestKind::Latency, int(ids.size()), ids);
        std::atomic<int> offline{0};
        const auto test = [&](const TestTarget &box) { offline += TestUrls(session, box, onResult); };
        auto tested = inBatches(ids, test, "URL test for batch done.");
        return {std::move(tested), offline};
    }

    TestedProfiles TestPasses::exits(const QList<int> &ids) {
        session->view()->testPassStarted(TestKind::Ip, int(ids.size()));
        return inBatches(ids, [this](const TestTarget &box) { LookUpExits(session, box); }, "Exit IP test for batch done.");
    }

    TestedProfiles TestPasses::speeds(const QList<int> &ids, const ResultHook &onResult) {
        session->view()->testPassStarted(TestKind::Speed, int(ids.size()));
        TestedProfiles tested;
        // One at a time, or they would take the bandwidth from each other.
        for (const int id : ids) {
            if (session->stopping()) break;
            const auto boxes = BoxesFor(loadInto(tested, {id}));
            if (!boxes.error.isEmpty()) LogForUser(EngineText::tr("Failed to build batch test config: ") + boxes.error);
            for (const auto &box : boxes.targets) MeasureSpeed(session, box, onResult);
        }
        return tested;
    }

    TestedProfiles TestPasses::runningSpeed(const ResultHook &onResult) {
        session->view()->testPassStarted(TestKind::Speed, 1);
        MeasureSpeed(session, TestTarget::running(), onResult);
        TestedProfiles tested;
        if (const auto profile = session->running()) tested[profile->gid] << profile->id;
        return tested;
    }

    TestedProfiles TestPasses::inBatches(const QList<int> &ids, const BoxTester &test, const QString &doneLine) {
        TestedProfiles tested;
        for (qsizetype from = 0; from < ids.size() && !session->stopping(); from += passBatchSize) {
            const auto batch = ids.mid(from, passBatchSize);
            const auto profiles = loadInto(tested, batch);
            // For the batch and not for each box: a poll for one box also brings the answers of the others.
            session->newTicket();
            const auto boxes = BoxesFor(profiles);
            if (!boxes.error.isEmpty()) LogForUser(EngineText::tr("Failed to build test config for batch: ") + boxes.error);
            if (boxes.targets.isEmpty()) continue;

            sideBySide(boxes.targets, test);
            LogForUser(doneLine);
            runOnUiThread([view = session->view(), batch] { view->testedProfilesChanged(batch); });
        }
        return tested;
    }

    void TestPasses::sideBySide(const QList<TestTarget> &boxes, const BoxTester &test) {
        // Shared, because the last one to finish may still be inside release() when this returns.
        const auto done = std::make_shared<QSemaphore>();
        for (const auto &box : boxes) {
            pool.start([box, &test, done] {
                test(box);
                done->release();
            });
        }
        done->acquire(int(boxes.size()));
    }
}
