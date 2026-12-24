// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/autoselector/AutoSelectorController.h"

#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/configs/AutoSelectorPlan.h"
#include "include/configs/generate.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineControl.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineText.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/autoselector/MemberRanking.h"
#include "include/stats/autoselector/AutoSelectorMonitor.hpp"

#include <QDateTime>
#include <QSet>
#include <QThread>

#include <algorithm>
#include <utility>

namespace Engine {
    namespace {
        // One job at a time, as they write the same pools. The thread is never deleted.
        void queueSelectorWork(const std::function<void()> &job) {
            static QObject *const worker = [] {
                auto *thread = new QThread;
                auto *object = new QObject;
                object->moveToThread(thread);
                thread->start();
                return object;
            }();
            runOnThread(job, worker);
        }

        void rememberBuild(const std::shared_ptr<Configs::Profile> &profile, const Configs::AutoSelectorBuildInfo &build) {
            const auto selector = profile->AutoSelector();
            if (selector == nullptr) return;
            QList<int> ids;
            QHash<int, QString> names;
            for (const auto &[tag, member] : build.members) {
                if (member == nullptr) continue;
                ids << member->id;
                names[member->id] = member->outbound ? member->outbound->shownName() : member->name;
            }
            const auto now = QDateTime::currentSecsSinceEpoch();
            selector->lastBuilt = ids;
            selector->lastBuiltAt = now;
            selector->RecordHistory(ids, names, now);
            Configs::dataManager->profilesRepo->Save(profile);
            LogForUser(EngineText::tr("[Auto selector] Running the best %1 of %2 ranked profiles.").arg(ids.size()).arg(selector->pool.size()));
        }

        // Whether some of them were in the last build.
        bool forgetDeletedMembers(const std::shared_ptr<Configs::Profile> &profile, Configs::autoSelector &selector) {
            QSet<int> members(selector.pool.cbegin(), selector.pool.cend());
            for (const int id : selector.lastBuilt) members << id;
            const auto deleted = Configs::dataManager->profilesRepo->MissingIds(members);
            if (!deleted) return false; // could not be found out
            const auto isDeleted = [&deleted](int id) { return deleted->contains(id); };
            const bool fromPool = selector.pool.removeIf(isDeleted) > 0;
            const bool fromBuild = selector.lastBuilt.removeIf(isDeleted) > 0;
            if (fromPool || fromBuild) Configs::dataManager->profilesRepo->Save(profile);
            return fromBuild;
        }
    }

    AutoSelectorController::AutoSelectorController(EngineControl *control, TestRunner *tests, QObject *parent)
        : QObject(parent), control(control), tests(tests) {
        using Stats::AutoSelectorMonitor;
        // Queued, as the monitor works on a thread of its own.
        const auto *monitor = Stats::autoSelectorMonitor;
        connect(monitor, &AutoSelectorMonitor::poolExhausted, this, &AutoSelectorController::onPoolExhausted, Qt::QueuedConnection);
        connect(EngineEvents::instance(), &EngineEvents::subscriptionGroupChanged, this, &AutoSelectorController::onSubscriptionGroupChanged);
    }

    void AutoSelectorController::startMonitorLoop() {
        ENGINE_CHECK_MAIN_THREAD();
        if (std::exchange(monitorRuns, true)) return;
        runOnNewThread([] { Stats::autoSelectorMonitor->Loop(); });
    }

    // Unconditional, both: the status has to go when an ordinary profile runs, too.
    void AutoSelectorController::noteBuilt(const std::shared_ptr<Configs::Profile> &ent, const QList<Configs::AutoSelectorBuildInfo> &builds) {
        Stats::autoSelectorMonitor->SetBuild(builds);
        const auto selector = Configs::RunningSelectorOf(ent);
        if (selector != nullptr && !builds.isEmpty()) rememberBuild(selector, builds.first());
    }

    void AutoSelectorController::noteStopped() {
        Stats::autoSelectorMonitor->Clear();
    }

    // ---- Starts ----

    bool AutoSelectorController::isRunning(int profileId) const {
        const auto running = control->runningSnapshot();
        return running != nullptr && running->id == profileId;
    }

    void AutoSelectorController::restart(int profileId) {
        control->start(StartRequest{.profileId = profileId, .interactive = false});
    }

    void AutoSelectorController::startRanked(int profileId, const std::function<void()> &start) {
        ENGINE_CHECK_MAIN_THREAD();
        rankedId = profileId;
        start();
        rankedId = -1;
    }

    void AutoSelectorController::whenSettled(const std::function<void()> &work) {
        if (control->connectionState() != ConnectionState::Connecting) return work();
        const auto waiting = std::make_shared<QMetaObject::Connection>();
        *waiting = connect(control, &EngineControl::connectionStateChanged, this, [this, waiting, work](ConnectionState state) {
            if (state == ConnectionState::Connecting) return;
            disconnect(*waiting);
            whenSettled(work); // another one who heard this may have begun a new start
        });
    }

    // ---- Ranking ----

    bool AutoSelectorController::rankBeforeStart(const std::shared_ptr<Configs::Profile> &ent, bool interactive,
                                                 const std::function<bool()> &wanted, const std::function<void()> &resume) {
        ENGINE_CHECK_MAIN_THREAD();
        const bool ranked = std::exchange(rankedId, -1) == ent->id;
        if (ranked || rankings > 0) return false;
        const auto selector = Configs::RunningSelectorOf(ent);
        // Behind other hops a test of ours would say nothing about a member, so there the core does all of it.
        if (selector == nullptr || Configs::SelectorBehindHops(ent)) return false;

        const auto start = [this, id = ent->id, resume] { startRanked(id, resume); };
        queueSelectorWork([=, this] {
            // Also puts the pool in order when nothing has to be measured: there may be newer results.
            const auto plan = Configs::PlanAndRerankAutoSelector(selector);
            const bool measure = plan.error.isEmpty() && plan.needsRanking;
            // Not runOnUiThread(), as this may be gone by then.
            QMetaObject::invokeMethod(this, [=, this] {
                if (measure && rankings == 0 && wanted()) rankAndStart(ent, selector, {}, interactive, start);
                else start();
            }, Qt::QueuedConnection);
        });
        return true;
    }

    void AutoSelectorController::rankAndStart(const ProfilePtr &profile, const ProfilePtr &selector, const QList<int> &stale, bool interactive,
                                              const std::function<void()> &start) {
        ++rankings;
        runOnNewThread([=, this] {
            const bool hasStarted = RankMembers(*tests, {selector, stale, interactive, start});
            runOnUiThread([=, this] {
                --rankings;
                if (hasStarted) rankAgainAfterEarlyStart(profile);
                else start();
            });
        });
    }

    void AutoSelectorController::rankAgainAfterEarlyStart(const ProfilePtr &profile) {
        ENGINE_CHECK_MAIN_THREAD();
        // The start still reads the pool, and which members it has taken is known only at its end.
        whenSettled([this, profile] {
            runOnNewThread([this, profile] {
                QList<int> ranked;
                const bool better = Configs::RerankAutoSelectorPoolBuildChanged(Configs::RunningSelectorOf(profile), &ranked);
                LogForUser(EngineText::tr("[Auto selector] Ranked %1 profiles.").arg(ranked.size()));
                if (!better) return;
                runOnUiThread([this, id = profile->id] {
                    if (control->connectionState() != ConnectionState::Running || !isRunning(id)) return;
                    LogForUser(EngineText::tr("[Auto selector] Every profile is measured and the best ones changed — rebuilding "
                                                 "with the full ranking."));
                    startRanked(id, [this, id] { restart(id); });
                });
            });
        });
    }

    // ---- Members that are lost ----

    void AutoSelectorController::onPoolExhausted(int selectorId) {
        const auto running = control->runningSnapshot();
        const auto runningSelector = Configs::RunningSelectorOf(running);
        const auto selector = Configs::dataManager->profilesRepo->GetProfile(selectorId);
        if (selector == nullptr || runningSelector == nullptr || runningSelector->id != selectorId) return;
        const int id = running->id;
        if (Configs::SelectorBehindHops(running)) return useNextBehindHops(selector, id);

        LogForUser(EngineText::tr("[Auto selector] Every running profile stopped working — rebuilding from the "
                                     "next best candidates."));
        const auto *settings = selector->AutoSelector();
        const auto stale = settings != nullptr ? settings->lastBuilt : QList<int>{};
        rankAndStart(running, selector, stale, false, [this, id] {
            if (isRunning(id)) startRanked(id, [this, id] { restart(id); });
        });
    }

    // These cannot be measured from here, so the next ones in the pool get their chance.
    void AutoSelectorController::useNextBehindHops(const ProfilePtr &selector, int profileId) {
        const auto *settings = selector->AutoSelector();
        const auto exhausted = settings != nullptr ? settings->lastBuilt : QList<int>{};
        queueSelectorWork([=, this] {
            const auto plan = Configs::PlanAutoSelector(selector);
            if (!plan.error.isEmpty() || plan.pool.size() <= plan.build.size()) return;
            Configs::DemoteAutoSelectorMembers(selector, plan, exhausted);
            QMetaObject::invokeMethod(this, [this, profileId] {
                if (!isRunning(profileId)) return;
                LogForUser(EngineText::tr("[Auto selector] Every running profile stopped working through the hops in front "
                                             "of it — rebuilding with the next candidates."));
                restart(profileId);
            }, Qt::QueuedConnection);
        });
    }

    void AutoSelectorController::onSubscriptionGroupChanged(int gid, const QList<int> &disturbed) {
        ENGINE_CHECK_MAIN_THREAD();
        if (gid < 0) return;
        const auto running = control->runningSnapshot();
        const auto runningSelector = Configs::RunningSelectorOf(running);
        const QSet<int> replaced(disturbed.cbegin(), disturbed.cend()); // these have kept their ids
        bool rebuild = false;
        for (const int id : Configs::dataManager->profilesRepo->GetProfileIdsByType("autoselector")) {
            const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
            const auto selector = profile != nullptr ? profile->AutoSelector() : nullptr;
            if (selector == nullptr || !selector->Tracks(gid)) continue;
            const bool lost = forgetDeletedMembers(profile, *selector);
            if (runningSelector == nullptr || runningSelector->id != id) continue;
            rebuild = lost || std::ranges::any_of(selector->lastBuilt, [&replaced](int member) { return replaced.contains(member); });
        }
        if (!rebuild) return;
        LogForUser(EngineText::tr("[Auto selector] The subscription replaced profiles it was running on — rebuilding."));
        restart(running->id);
    }
}
