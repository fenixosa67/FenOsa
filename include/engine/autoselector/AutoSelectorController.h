// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QObject>

#include <functional>
#include <memory>

namespace Configs {
    class Profile;
    class autoSelector;
    struct AutoSelectorBuildInfo;
}

namespace Engine {
    class EngineControl;
    class TestRunner;

    // Keeps the pools of the auto selectors in order: ranks one before it starts, starts it again with others when none of its
    // members works any more or when an update of a subscription has replaced them. Main thread, where nothing else is said.
    class AutoSelectorController : public QObject {
        Q_OBJECT

    public:
        // Both must live longer than this.
        AutoSelectorController(EngineControl *control, TestRunner *tests, QObject *parent = nullptr);

        // Once the core can be asked. Later calls do nothing.
        void startMonitorLoop();

        // For a start of this profile. True: wait, `resume` will be called on the main thread and has to begin the start again; this
        // then lets it pass. No measuring begins once wanted() is false.
        bool rankBeforeStart(const std::shared_ptr<Configs::Profile> &ent, bool interactive, const std::function<bool()> &wanted,
                             const std::function<void()> &resume);

        // Any thread, both. `builds` is what the core has just begun to run; empty when that has no selector in it.
        void noteBuilt(const std::shared_ptr<Configs::Profile> &ent, const QList<Configs::AutoSelectorBuildInfo> &builds);
        void noteStopped();

    private:
        using ProfilePtr = std::shared_ptr<Configs::Profile>;

        // `profile` is what runs or will run: the selector, or a chain with it.
        void rankAndStart(const ProfilePtr &profile, const ProfilePtr &selector, const QList<int> &stale, bool interactive,
                          const std::function<void()> &start);
        void rankAgainAfterEarlyStart(const ProfilePtr &profile);
        // Calls `start`, and lets rankBeforeStart() know that this one is ranked already.
        void startRanked(int profileId, const std::function<void()> &start);
        void restart(int profileId);
        [[nodiscard]] bool isRunning(int profileId) const;
        // Now, unless a start is under way: then when that is over.
        void whenSettled(const std::function<void()> &work);

        void onPoolExhausted(int selectorId);
        void useNextBehindHops(const ProfilePtr &selector, int profileId);
        void onSubscriptionGroupChanged(int gid, const QList<int> &disturbed);

        EngineControl *const control;
        TestRunner *const tests;
        // While one of our own rankings runs, another start takes the pool as it is.
        int rankings = 0;
        int rankedId = -1; // only during startRanked()
        bool monitorRuns = false;
    };
}
