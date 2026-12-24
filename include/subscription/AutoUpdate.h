// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QtGlobal>

namespace Configs {
    class Group;
}

namespace Subscription {
    // How often a subscription is updated by itself, and who has decided it.
    struct AutoUpdatePlan {
        enum class Source { off, global, group, server };
        qint64 interval = 0; // seconds, 0 for never
        Source source = Source::off;
    };

    // What the server asks for goes first, if it is to be heard; then the group's own interval; then the one for all.
    AutoUpdatePlan ResolveAutoUpdate(const Configs::Group &group);
}
