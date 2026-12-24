// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <functional>

// The thread on which profiles are brought up and taken down on the core: one at a time, in the order they were asked for.
namespace Engine::OrderedWork {
    // From any thread.
    void Post(const std::function<void()> &work);

    // For the work itself: runs a piece on the main thread and waits for it. Nothing else runs here meanwhile, so the next work
    // finds what the piece has done.
    void OnMainThread(const std::function<void()> &piece);
}
