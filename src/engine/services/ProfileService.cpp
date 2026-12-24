// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/ProfileService.h"

#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineHost.h"
#include "include/engine/Lifecycle.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/services/ImportService.h"
#include "include/engine/services/ServiceAnswers.h"
#include "include/session/Running.h"
#include "include/subscription/GroupUpdater.h"

#include <QHash>
#include <QSet>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace Engine::ProfileService {
    namespace {
        using ProfilePtr = std::shared_ptr<Configs::Profile>;

        Configs::ProfilesRepo &saved() { return *Configs::dataManager->profilesRepo; }
        Configs::GroupsRepo &groups() { return *Configs::dataManager->groupsRepo; }

        // Whether what runs, or what would run again after a restart of the core, was built with it.
        bool isInUse(int id) { return id == Lifecycle::ResumeTargetId() || Session::RunningUses(id); }

        void askForRestart(RestartReason reason) {
            if (auto *engine = host()) engine->noteRestartNeeded(reason);
        }

        // Ids by the group they are in, with the groups in the order in which they came up.
        class ByGroup {
        public:
            void add(int groupId, int profileId) {
                if (!m_ids.contains(groupId)) m_groups << groupId;
                m_ids[groupId] << profileId;
            }
            [[nodiscard]] const QList<int> &groupIds() const { return m_groups; }
            [[nodiscard]] QList<int> in(int groupId) const { return m_ids.value(groupId); }

            void announceLoss() const {
                for (const int groupId : m_groups) EngineEvents::SubscriptionGroupChanged(groupId, in(groupId));
            }

        private:
            QList<int> m_groups;
            QHash<int, QList<int>> m_ids;
        };

        // The saved ones, each once.
        QList<ProfilePtr> load(const QList<int> &ids) {
            QList<ProfilePtr> profiles;
            QSet<int> seen;
            for (const auto &profile : saved().GetProfileBatch(ids)) {
                if (seen.contains(profile->id)) continue;
                seen << profile->id;
                profiles << profile;
            }
            return profiles;
        }

        // Which of them the deletion has left.
        QSet<int> deleteAll(const QList<int> &ids) {
            auto gone = ids;
            QSet<int> left;
            if (saved().BatchDeleteProfiles(gone, false)) {
                left = QSet<int>(ids.cbegin(), ids.cend()).subtract(QSet<int>(gone.cbegin(), gone.cend()));
            } else {
                for (const auto &profile : saved().GetProfileBatch(ids)) left << profile->id;
            }
            return left;
        }

        void clearResult(Configs::Profile &profile, TestKind kind) {
            switch (kind) {
                case TestKind::Latency: profile.SetLatency(0); return;
                case TestKind::Ip:
                    profile.ip_out.clear();
                    profile.test_country.clear();
                    return;
                case TestKind::Speed:
                    profile.dl_speed.clear();
                    profile.ul_speed.clear();
                    return;
            }
        }
    }

    std::optional<ServiceError> Delete(const QList<int> &profileIds, int *deleted, const DeleteOptions &options) {
        ENGINE_CHECK_MAIN_THREAD();
        if (deleted != nullptr) *deleted = 0;

        const auto profiles = load(profileIds);
        if (profiles.isEmpty()) return std::nullopt;
        QList<int> ids;
        for (const auto &profile : profiles) ids << profile->id;

        if (options.stopRunning) {
            if (ids.contains(Lifecycle::ResumeTargetId())) Lifecycle::StopRunningProfile(false, true, false, options.interactive);
        } else if (const auto *engine = host()) {
            const auto running = engine->runningSnapshot();
            if (running != nullptr && ids.contains(running->id)) return ServiceError{409, u"busy"_s, u"One of the profiles is running"_s};
        }

        const bool wasInUse = std::ranges::any_of(ids, isInUse);
        // None of them runs any more. One that the core would still start again after a crash could not be deleted, so it has to be
        // forgotten first.
        if (const int target = Lifecycle::ResumeTargetId(); ids.contains(target)) Lifecycle::ForgetResumeTarget(target);

        const auto left = deleteAll(ids);
        QList<int> gone;
        ByGroup lost;
        for (const auto &profile : profiles) {
            if (left.contains(profile->id)) continue;
            gone << profile->id;
            lost.add(profile->gid, profile->id);
        }
        if (deleted != nullptr) *deleted = static_cast<int>(gone.size());
        if (!gone.isEmpty()) {
            if (wasInUse) askForRestart(RestartReason::Profile);
            lost.announceLoss();
            EngineEvents::ProfilesRemoved(gone);
        }

        const auto survivor = std::ranges::find_if(ids, [&left](int id) { return left.contains(id); });
        if (survivor == ids.end()) return std::nullopt;
        return ServiceError{500, u"internal"_s, u"Could not delete profile %1"_s.arg(*survivor)};
    }

    std::optional<ServiceError> Add(const ProfilePtr &profile, int groupId) {
        ENGINE_CHECK_MAIN_THREAD();
        if (groups().GetGroup(groupId) == nullptr) return UnknownGroup(groupId);
        auto added = profile;
        if (!saved().AddProfile(added, groupId)) return ServiceError{500, u"internal"_s, u"Could not save the profile"_s};
        EngineEvents::ProfilesChanged({added->id});
        return std::nullopt;
    }

    std::optional<ServiceError> Save(const QList<ProfilePtr> &profiles) {
        ENGINE_CHECK_MAIN_THREAD();
        std::optional<ServiceError> missing;
        QList<ProfilePtr> changed;
        QList<int> ids;
        for (const auto &profile : profiles) {
            if (profile == nullptr) continue;
            if (saved().Save(profile)) {
                changed << profile;
                ids << profile->id;
            } else if (!missing) {
                missing = ServiceError{404, u"not_found"_s, u"Profile %1 was deleted meanwhile"_s.arg(profile->id)};
            }
        }
        if (changed.isEmpty()) return missing;

        Configs::RepositionLater(changed, Configs::SortInput::Config);
        if (std::ranges::any_of(ids, isInUse)) askForRestart(RestartReason::Profile);
        EngineEvents::ProfilesChanged(ids);
        return missing;
    }

    int RemoveUnavailable(QList<int> profileIds) {
        ENGINE_CHECK_MAIN_THREAD();
        const auto group = groups().CurrentGroup();
        if (group == nullptr) return 0;
        const auto ids = profileIds.isEmpty() ? group->Profiles() : std::move(profileIds);
        const auto latencies = saved().GetLatencies(ids);
        if (!latencies) return 0;

        QList<int> dead;
        for (const int id : ids) {
            const auto latency = latencies->constFind(id);
            if (latency != latencies->cend() && Configs::Profile::IsUnavailable(*latency)) dead << id;
        }
        // Takes the running one off the list.
        if (dead.isEmpty() || !saved().BatchDeleteProfiles(dead) || dead.isEmpty()) return 0;
        EngineEvents::ProfilesRemoved(dead);
        return static_cast<int>(dead.size());
    }

    int ClearTestResults(const QList<int> &profileIds, QList<int> *groupIds, std::optional<TestKind> kind) {
        ENGINE_CHECK_MAIN_THREAD();
        if (groupIds != nullptr) groupIds->clear();
        const auto profiles = saved().GetProfileBatch(profileIds);
        if (profiles.isEmpty()) return 0;
        QSet<int> touched;
        for (const auto &profile : profiles) {
            if (kind) {
                clearResult(*profile, *kind);
            } else {
                profile->ClearTestResults();
            }
            touched << profile->gid;
        }
        saved().SaveBatch(profiles);
        if (groupIds != nullptr) *groupIds = touched.values();
        return static_cast<int>(profiles.size());
    }
}
