// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>

#include <functional>
#include <memory>

namespace Configs {
    class Profile;
}

namespace Engine {
    class TestRunner;

    struct MemberRanking {
        std::shared_ptr<Configs::Profile> selector;
        QList<int> stale; // members whose last result means nothing any more
        bool interactive = false; // asked for by a person
        // Main thread, at most once: as soon as enough members work, while the rest are still being measured.
        std::function<void()> startEarly;
    };

    // Measures the members that have no fresh result, and puts the pool in order. Returns when all of that is done, so not for
    // the main thread. True when startEarly was called: then the order is not final, and the caller has to rank once more.
    bool RankMembers(TestRunner &tests, const MemberRanking &ranking);
}
