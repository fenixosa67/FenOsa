// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <functional>

// The connection for code that knows nothing of the engine's inside, such as an update of a subscription. The engine installs what is
// behind it as soon as it has a connection to speak of; before that nothing runs, and nothing happens.
namespace Engine::Lifecycle {
    using StopHandler = std::function<void(bool crash, bool block, bool manual, bool interactive)>;
    void SetStopHandler(StopHandler handler);

    // Ends the connection. With `block` it returns when that is done, and events are handled meanwhile. If a start is under way, it
    // is waited for first. After a crash or while the program ends it never waits. Without `interactive` problems only go to the log.
    void StopRunningProfile(bool crash, bool block, bool manual, bool interactive = true);

    struct StateHooks {
        std::function<int()> resumeTarget;
        std::function<void(int profileId, bool persist)> setResumeTarget;
        std::function<bool(int profileId, bool persist)> clearResumeTargetIf;
        std::function<int()> runningId;
    };
    void SetStateHooks(StateHooks hooks);

    // Any thread. The resume target is what a new core starts again after the old one has crashed. While it waits for that it does
    // not count as running.
    int ResumeTargetId();
    int RunningProfileId(); // Configs::NoProfileId if there is none
    void ClearResumeTarget(); // until something is started again; the next launch still remembers it
    bool ForgetResumeTarget(int profileId); // for good, if it is this one
}
