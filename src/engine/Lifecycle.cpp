// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/Lifecycle.h"

#include "include/base/Log.h"
#include "include/database/Choices.h"

#include <mutex>
#include <utility>

namespace Engine::Lifecycle {
    namespace {
        struct Installed {
            StopHandler stop;
            StateHooks state;
        };
        std::mutex guard;
        Installed installed;

        // A copy, so that it can be called without the lock: it may well come back here.
        template<typename Pick>
        auto current(const Pick &pick) {
            const std::scoped_lock lock(guard);
            return pick(installed);
        }

        int idFrom(std::function<int()> StateHooks::*hook) {
            const auto ask = current([hook](const Installed &all) { return all.state.*hook; });
            return ask ? ask() : Configs::NoProfileId;
        }
    }

    void SetStopHandler(StopHandler handler) {
        const std::scoped_lock lock(guard);
        installed.stop = std::move(handler);
    }

    void SetStateHooks(StateHooks hooks) {
        const std::scoped_lock lock(guard);
        installed.state = std::move(hooks);
    }

    void StopRunningProfile(bool crash, bool block, bool manual, bool interactive) {
        if (const auto stop = current([](const Installed &all) { return all.stop; })) {
            stop(crash, block, manual, interactive);
        } else {
            LOG_WARN("There is nothing yet that could stop a connection");
        }
    }

    int ResumeTargetId() { return idFrom(&StateHooks::resumeTarget); }
    int RunningProfileId() { return idFrom(&StateHooks::runningId); }

    void ClearResumeTarget() {
        if (const auto set = current([](const Installed &all) { return all.state.setResumeTarget; })) set(Configs::NoProfileId, false);
    }

    bool ForgetResumeTarget(int profileId) {
        const auto clear = current([](const Installed &all) { return all.state.clearResumeTargetIf; });
        return clear && clear(profileId, true);
    }
}
