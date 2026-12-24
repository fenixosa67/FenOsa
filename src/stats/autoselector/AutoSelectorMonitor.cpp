// FenOsa · 2026-12-23 · GPL-3.0
#include "include/stats/autoselector/AutoSelectorMonitor.hpp"

#include "include/api/RPC.h"
#include "include/base/App.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/Profile.h"

#include <QMutexLocker>
#include <QThread>

#include <algorithm>
#include <utility>

namespace Stats {
    namespace {
        constexpr unsigned long selectorPauseMs = 2000;
        constexpr qint64 latencySaveEveryMs = 60 * 1000;

        constexpr qint64 failingGraceMs = 20 * 1000;
        constexpr qint64 rebuildPauseLeastMs = 60 * 1000;
        constexpr qint64 rebuildPauseMostMs = 10 * 60 * 1000;

        constexpr int latencyFailed = -1;

        // What the core says about one server.
        class ServerReport {
        public:
            explicit ServerReport(const libcore::AutoSelectorMember &member) : member(member), state(member.state.value_or("")) {}

            // "untested" has not failed yet, and "suspect" does pass the checks, which are all that a new pool would go by.
            [[nodiscard]] bool isUsable() const { return works() || state == "untested" || state == "suspect"; }

            // Nothing where the checks leave it open.
            [[nodiscard]] std::optional<int> latency() const {
                if (member.probes.value_or(0) == 0) return std::nullopt;
                if (state == "dead") return latencyFailed;
                if (!works()) return std::nullopt;
                // Its other traffic slows the checks of a server in use down, so there the best time is the honest one.
                const bool inUse = member.selected.value_or(false) || member.selected_udp.value_or(false);
                if (const int best = member.min_ms.value_or(0); inUse && best > 0) return best;
                if (const int average = member.average_ms.value_or(0); average > 0) return average;
                return std::nullopt;
            }

        private:
            [[nodiscard]] bool works() const { return state == "ok" || state == "degraded"; }

            const libcore::AutoSelectorMember &member;
            std::string state;
        };
    }

    AutoSelectorMonitor *autoSelectorMonitor = new AutoSelectorMonitor;

    // ---- PoolExhaustion ----

    bool PoolExhaustion::look(bool failing, bool anyUsable, qint64 nowMs) {
        if (anyUsable) pauseMs = 0;
        if (!failing) {
            failingSinceMs.reset();
            return false;
        }
        if (!failingSinceMs) failingSinceMs = nowMs;
        if (nowMs - *failingSinceMs < failingGraceMs) return false;
        if (lastActedMs && nowMs - *lastActedMs < pauseMs) return false;

        failingSinceMs.reset();
        lastActedMs = nowMs;
        pauseMs = std::clamp(pauseMs * 2, rebuildPauseLeastMs, rebuildPauseMostMs);
        return true;
    }

    // ---- AutoSelectorMonitor ----

    void AutoSelectorMonitor::SetBuild(const QList<Configs::AutoSelectorBuildInfo> &selectors) {
        const QMutexLocker locker(&mutex);
        pool = Pool{.run = pool.run + 1};
        exhaustion.newPool();
        if (selectors.isEmpty()) return;

        const auto &selector = selectors.first(); // a configuration has at most one
        pool.watched = true;
        pool.tag = selector.groupTag;
        pool.upstream = selector.upstream;
        if (selector.profile) pool.profileId = selector.profile->id;
        for (const auto &[tag, server] : selector.members) {
            if (server) pool.profilesByTag.insert(tag, server->id);
        }
        lastSaveMs = MonotonicMs();
    }

    void AutoSelectorMonitor::Clear() {
        saveLatencies();
        SetBuild({});
    }

    void AutoSelectorMonitor::Loop() {
        while (true) {
            QThread::msleep(selectorPauseMs);
            look();
        }
    }

    void AutoSelectorMonitor::look() {
        int run = 0;
        std::string tag;
        {
            const QMutexLocker locker(&mutex);
            if (!pool.watched) return;
            run = pool.run;
            tag = pool.tag.toStdString();
        }

        bool answered = false;
        const auto answer = API::defaultClient->QueryAutoSelectors(&answered);
        if (!answered) return;
        const auto status =
            std::find_if(answer.groups.begin(), answer.groups.end(), [&tag](const auto &group) { return group.tag.value_or("") == tag; });
        if (status == answer.groups.end()) return;

        int profileId = -1;
        bool actNow = false, saveNow = false;
        {
            const QMutexLocker locker(&mutex);
            if (pool.run != run) return; // the answer is about a pool that is gone
            profileId = pool.profileId;

            bool anyUsable = false;
            pool.latencies.clear();
            for (const auto &member : status->members) {
                const ServerReport report(member);
                anyUsable = anyUsable || report.isUsable();
                const int id = pool.profilesByTag.value(QString::fromStdString(member.tag.value_or("")), -1);
                if (const auto latency = report.latency(); latency && id >= 0) pool.latencies.append({id, *latency});
            }

            // The core has stopped checking: this computer is offline, which is not the servers' fault.
            const bool suspended = status->suspended.value_or(false);
            pool.conclusive = !suspended && !pool.upstream;

            const bool tried = status->members_probed.value_or(0) > 0 && status->phase.value_or("") != "starting";
            const auto nowMs = MonotonicMs();
            actNow = exhaustion.look(tried && !anyUsable && !suspended, anyUsable, nowMs);
            saveNow = nowMs - lastSaveMs >= latencySaveEveryMs;
        }

        if (saveNow) saveLatencies();
        if (!actNow) return;
        if (!hasNetwork()) {
            LogForUser(QObject::tr("[Auto selector] Every profile is failing, but this machine has no "
                                    "network connection — keeping the current pool."));
            return;
        }
        emit poolExhausted(profileId);
    }

    void AutoSelectorMonitor::saveLatencies() {
        QList<std::pair<int, int>> latencies;
        {
            const QMutexLocker locker(&mutex);
            if (!pool.conclusive) return;
            latencies = pool.latencies;
            lastSaveMs = MonotonicMs();
        }

        QList<std::shared_ptr<Configs::Profile>> changed;
        for (const auto &[id, latency] : std::as_const(latencies)) {
            const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
            if (!profile || profile->latency == latency) continue;
            profile->SetLatency(latency);
            changed << profile;
        }
        if (changed.isEmpty()) return;
        Configs::dataManager->profilesRepo->SaveColumns(changed, Configs::ProfileColumn::Latency);
        Configs::RepositionLater(changed, Configs::SortInput::TestResult);
    }

    // The core can be slow to notice that there is none; when it does not answer, there may be one.
    bool AutoSelectorMonitor::hasNetwork() {
        bool answered = false;
        const auto way = API::defaultClient->GetDefaultInterface(&answered);
        return !answered || !way.name.value_or("").empty();
    }
}
