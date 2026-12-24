// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <memory>

namespace Engine::Measuring {
    struct TestTarget;
    class TestSession;

    // The address and the country that the world sees behind each profile of the box. Returns when the core is done.
    void LookUpExits(const std::shared_ptr<TestSession> &session, const TestTarget &target);
}
