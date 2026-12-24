// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EngineTypes.h"

#include <QList>

// Generated from the core's .proto file, in libcore.pb.h.
namespace libcore { struct SpeedTestResult; }

namespace Engine {
    // Whoever shows how a test of servers goes on. The calls come at once and in order, never through a queue: otherwise the
    // start of one test could be shown after the end of the next.
    class TestObserver {
    public:
        virtual ~TestObserver() = default;

        // --- On the threads of the test ---

        // Comes again for each pass, with the count from the beginning.
        virtual void testPassStarted(TestKind kind, int profiles, const QList<int> &latencyIds = {}) {}
        // One more profile has its answer, good or bad.
        virtual void testAnswered() {}
        virtual void testEnded() {}

        // --- On the main thread ---

        virtual void speedSampled(const libcore::SpeedTestResult &soFar) {}
        // These profiles have new results, or lost some.
        virtual void testedProfilesChanged(const QList<int> &profileIds) {}
    };
}
