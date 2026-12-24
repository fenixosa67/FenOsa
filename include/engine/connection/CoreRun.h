// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EngineTypes.h"
#include "include/engine/FrontEnd.h"

#include <QString>

#include <functional>
#include <memory>

namespace Configs {
    class BuildConfigResult;
    class Profile;
}

// One conversation with the core each: bring a built profile up, or take the running one down. For the ordered work thread.
namespace Engine::CoreRun {
    struct Launch {
        std::shared_ptr<Configs::Profile> profile;
        std::shared_ptr<Configs::BuildConfigResult> config;
        // Someone is there to be asked and told.
        bool interactive = true;
        // Main thread, after missing geo files have been downloaded without asking; empty when that is not to be done.
        std::function<void()> geoFilesInstalled;
    };

    struct Launched {
        StartOutcome outcome = StartOutcome::Started;
        QString error;
    };

    Launched Start(const Launch &launch, const PolicyRef &policy);

    struct Stopped {
        bool ok = true;
        QString error; // what the core said; empty when it did not answer
    };

    Stopped Stop(int timeoutMs);
}
