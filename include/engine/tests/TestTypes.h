// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QHash>
#include <QList>

#include <functional>
#include <memory>

namespace Configs {
    class Profile;
}

namespace Engine {
    // Main thread, once for each profile whose URL or speed result has been set; never for an inconclusive one.
    using ResultHook = std::function<void(const std::shared_ptr<Configs::Profile> &)>;
}

namespace Engine::Measuring {
    using TestedProfiles = QHash<int, QList<int>>; // by group
}
