// FenOsa · 2026-12-23 · GPL-3.0
#include "include/stats/traffic/TrafficLooper.hpp"

#include "include/api/RPC.h"
#include "include/base/App.h"
#include "include/base/Threads.h"
#include "include/configs/generate.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/Profile.h"
#include "include/stats/traffic/TrafficStatsManager.hpp"

#include <QMutexLocker>
#include <QSet>
#include <QThread>

#include <utility>

namespace Stats {
    namespace {
        constexpr unsigned long lookPauseMs = 500;
        constexpr qint64 tellEveryMs = 1000;
        constexpr qint64 saveEveryMs = 10000;
        // After a longer pause (the computer was asleep) the bytes say nothing about the speed.
        constexpr qint64 longestLookMs = 2000;
        constexpr size_t windowLooks = 3;

        qint64 countOf(const std::map<std::string, int64_t> &counters, const std::string &tag) {
            const auto found = counters.find(tag);
            return found == counters.end() ? 0 : found->second;
        }

        // True once per period. Half a look early is fine: waiting for the next one would make the gaps uneven.
        class TellingTime {
        public:
            bool hasCome(qint64 nowMs) {
                if (nowMs - lastMs < tellEveryMs - static_cast<qint64>(lookPauseMs) / 2) return false;
                lastMs = nowMs;
                return true;
            }

        private:
            qint64 lastMs = 0;
        };

        void tellSink(const TrafficSample &sample) {
            runOnUiThread([sample] {
                if (auto *sink = CurrentStatsSink()) sink->onTrafficSample(sample);
            });
        }

        // Each one once, though a profile can be in several chains: an auto selector is in those of all its members.
        template<typename Chains, typename Wanted>
        QList<std::shared_ptr<Configs::Profile>> storedProfiles(const Chains &chains, Wanted wanted) {
            QList<std::shared_ptr<Configs::Profile>> found;
            QSet<int> seen;
            for (const auto &chain : chains) {
                if (!wanted(chain)) continue;
                for (const auto &profile : chain.profiles) {
                    if (profile->id < 0 || seen.contains(profile->id)) continue;
                    seen << profile->id;
                    found << profile;
                }
            }
            return found;
        }
    }

    TrafficLooper *trafficLooper = new TrafficLooper;

    // ---- RateWindow ----

    void RateWindow::add(qint64 durationMs, const Bytes &bytes) {
        if (durationMs > longestLookMs) clear();
        else if (durationMs > 0) looks.push_back({durationMs, bytes});
        if (looks.size() > windowLooks) looks.pop_front();
    }

    TrafficSample RateWindow::rates() const {
        qint64 durationMs = 0;
        Bytes sum;
        for (const auto &look : looks) {
            durationMs += look.durationMs;
            sum.proxyDown += look.bytes.proxyDown;
            sum.proxyUp += look.bytes.proxyUp;
            sum.directDown += look.bytes.directDown;
            sum.directUp += look.bytes.directUp;
        }
        TrafficSample sample;
        if (durationMs == 0) return sample;
        const auto perSecond = [durationMs](qint64 bytes) { return static_cast<double>(bytes) * 1000.0 / static_cast<double>(durationMs); };
        sample.proxyDown = perSecond(sum.proxyDown);
        sample.proxyUp = perSecond(sum.proxyUp);
        sample.directDown = perSecond(sum.directDown);
        sample.directUp = perSecond(sum.directUp);
        return sample;
    }

    // ---- TrafficLooper ----

    void TrafficLooper::Loop() {
        TellingTime tellingTime;
        auto lastSaveMs = MonotonicMs();
        while (true) {
            QThread::msleep(lookPauseMs);

            TrafficSample sample;
            {
                const QMutexLocker locker(&mutex);
                sample.coreRunning = running;
                if (sample.coreRunning) {
                    look();
                    sample = window.rates();
                    sample.coreRunning = true;
                } else {
                    window.clear();
                }
            }

            const auto nowMs = MonotonicMs();
            if (sample.coreRunning && nowMs - lastSaveMs >= saveEveryMs) {
                lastSaveMs = nowMs;
                save();
            }
            if (tellingTime.hasCome(nowMs)) tellSink(sample);
        }
    }

    void TrafficLooper::look() {
        const auto counted = API::defaultClient->QueryStats(); // since the look before
        const auto nowMs = MonotonicMs();
        const auto durationMs = lastLookMs > 0 ? nowMs - lastLookMs : 0;
        lastLookMs = nowMs;

        RateWindow::Bytes bytes;
        for (auto &chain : chains) {
            const auto up = countOf(counted.ups, chain.tag);
            const auto down = countOf(counted.downs, chain.tag);
            if (up == 0 && down == 0) continue;
            for (const auto &profile : chain.profiles) {
                profile->traffic_uplink += up;
                profile->traffic_downlink += down;
                trafficStatsManager->AddConfigDelta(profile->id, up, down);
            }
            chain.unsaved = true;
            bytes.proxyUp += up;
            bytes.proxyDown += down;
        }

        static const std::string directTag = "direct";
        bytes.directUp = countOf(counted.ups, directTag);
        bytes.directDown = countOf(counted.downs, directTag);
        trafficStatsManager->AddConfigDelta(DIRECT_STAT_PROFILE_ID, bytes.directUp, bytes.directDown);

        window.add(durationMs, bytes);
    }

    void TrafficLooper::save() {
        QList<std::shared_ptr<Configs::Profile>> changed;
        {
            const QMutexLocker locker(&mutex);
            changed = storedProfiles(chains, [](const Chain &chain) { return chain.unsaved; });
            for (auto &chain : chains) chain.unsaved = false;
        }
        if (changed.isEmpty()) return;
        Configs::dataManager->profilesRepo->SaveTraffic(changed);
        // Here and not with each look, so that a list sorted by traffic keeps still for a while.
        Configs::RepositionLater(changed, Configs::SortInput::Traffic);
    }

    void TrafficLooper::BeginRun(const QList<Configs::TrafficChainGroup> &given) {
        QList<Chain> usable;
        for (const auto &chain : given) {
            auto profiles = chain.profiles;
            profiles.removeAll(nullptr);
            if (!chain.watchTag.isEmpty() && !profiles.isEmpty()) usable << Chain{chain.watchTag.toStdString(), profiles};
        }
        {
            const QMutexLocker locker(&mutex);
            chains = usable;
            window.clear();
            lastLookMs = MonotonicMs();
        }
        rememberNames(usable);
        running = true;
    }

    void TrafficLooper::EndRun() {
        running = false;
        {
            const QMutexLocker locker(&mutex);
            look();
        }
        save();
    }

    void TrafficLooper::rememberNames(const QList<Chain> &chains) {
        trafficStatsManager->EnsureDirectMeta();
        for (const auto &profile : storedProfiles(chains, [](const Chain &) { return true; })) {
            const auto group = Configs::dataManager->groupsRepo->GetGroup(profile->gid);
            trafficStatsManager->SnapshotConfigMeta(profile->id, profile->outbound ? profile->outbound->shownName() : profile->name,
                                                    group ? group->name : QString(), profile->type, Configs::DisplayEffectiveAddress(profile));
        }
    }
}
