// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/tests/TestTypes.h"

namespace Engine::Measuring {
    struct TestTarget;
    class TestSession;

    // Measures the one profile of the box, or the running one, and shows the speed so far meanwhile. Returns when it is over.
    void MeasureSpeed(const std::shared_ptr<TestSession> &session, const TestTarget &target, const ResultHook &onResult);
}
