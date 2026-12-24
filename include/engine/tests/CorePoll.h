// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QtClassHelperMacros>

#include <atomic>
#include <functional>
#include <memory>

namespace Engine::Measuring {
    // Calls `look` again and again on a thread of its own for as long as this exists. A call that has begun by then may still
    // be waiting for the core, and nobody waits for it, so `look` has to own what it uses.
    class CorePoll {
    public:
        CorePoll(int intervalMs, std::function<void()> look);
        ~CorePoll() { *over = true; }
        Q_DISABLE_COPY_MOVE(CorePoll)

    private:
        std::shared_ptr<std::atomic<bool>> over = std::make_shared<std::atomic<bool>>(false);
    };
}
