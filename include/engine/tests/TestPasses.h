// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EngineTypes.h"
#include "include/engine/tests/TestTypes.h"

#include <QThreadPool>

#include <functional>
#include <memory>

namespace Engine::Measuring {
    struct TestTarget;
    class TestSession;

    // One kind of test for a list of profiles, however long. All on the thread of the session, and they return when the core is
    // done; TestSession::settle() then waits for the results.
    class TestPasses {
    public:
        explicit TestPasses(std::shared_ptr<TestSession> session);

        struct UrlPass {
            TestedProfiles tested;
            int offline = 0; // how many of them could not be tested, as this computer was offline
        };

        UrlPass urls(const QList<int> &ids, const ResultHook &onResult = {});
        TestedProfiles exits(const QList<int> &ids);
        TestedProfiles speeds(const QList<int> &ids, const ResultHook &onResult = {});
        TestedProfiles runningSpeed(const ResultHook &onResult);

    private:
        using BoxTester = std::function<void(const TestTarget &)>;

        // `doneLine`: for the log after every batch.
        TestedProfiles inBatches(const QList<int> &ids, const BoxTester &test, const QString &doneLine);
        void sideBySide(const QList<TestTarget> &boxes, const BoxTester &test);

        const std::shared_ptr<TestSession> session;
        QThreadPool pool; // last: its destructor waits for the tests, which use the rest
    };
}
