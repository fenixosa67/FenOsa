// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/tests/TestTypes.h"

namespace Engine::Measuring {
    struct TestTarget;
    class TestSession;

    // How long an HTTP GET of the test address takes through each profile of the box. Returns when the core is done, with the
    // number of those that failed only because this computer was offline.
    int TestUrls(const std::shared_ptr<TestSession> &session, const TestTarget &target, const ResultHook &onResult);
}
