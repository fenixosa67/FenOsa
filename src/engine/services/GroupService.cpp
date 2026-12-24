// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/GroupService.h"

#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineHost.h"
#include "include/engine/Lifecycle.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/services/ServiceAnswers.h"
#include "include/session/Running.h"

#include <algorithm>

namespace Engine::GroupService {
    namespace {
        using GroupPointer = std::shared_ptr<Configs::Group>;
        using Subscription::UpdateOutcome;

        // In the order of their tabs. A group without a tab cannot be seen, so it does not count.
        QList<GroupPointer> groupsWithTab() {
            QList<GroupPointer> groups;
            for (const int id : Configs::dataManager->groupsRepo->GetGroupsTabOrder()) {
                auto group = Configs::dataManager->groupsRepo->GetGroup(id);
                if (group && !groups.contains(group)) groups << std::move(group);
            }
            return groups;
        }

        // The group to show instead of this one: the tab before it, for the first one the tab after it, otherwise any. -1: none.
        int groupInsteadOf(int id) {
            const auto groups = groupsWithTab();
            const auto place = std::ranges::find(groups, id, &Configs::Group::id) - groups.cbegin();
            const auto other = place == groups.size() ? 0 : place == 0 ? 1 : place - 1;
            return other < groups.size() ? groups.at(other)->id : -1;
        }

        void askForRestart() {
            if (auto *engine = host()) engine->noteRestartNeeded(RestartReason::Group);
        }

        ServiceError conflict(const QString &code, const QString &message) { return {409, code, message}; }
        ServiceError notSaved(const QString &message) { return {500, QStringLiteral("internal"), message}; }

        // Collects the outcomes of several updates, on the main thread.
        struct UpdateRound {
            QList<UpdateOutcome> outcomes;
            qsizetype missing;
            UpdateAllDone done;

            void arrived(qsizetype place, const UpdateOutcome &outcome) {
                outcomes[place] = outcome;
                if (--missing == 0 && done) done(outcomes);
            }
        };
    }

    std::optional<ServiceError> Add(const NewGroup &spec, int *groupId) {
        ENGINE_CHECK_MAIN_THREAD();
        const auto group = Configs::GroupsRepo::NewGroup();
        group->name = spec.name.trimmed();
        group->url = spec.url.trimmed();
        group->skip_auto_update = !spec.autoUpdate;
        group->route_id = std::max(spec.routeId, -1);
        group->import_sub_route = spec.importRoute;

        if (group->name.isEmpty()) return BadRequest(QStringLiteral("The group needs a name"));
        if (!group->url.isEmpty() && !IsWebUrl(group->url)) return BadRequest(QStringLiteral("The subscription URL must be an http or https URL"));
        if (group->route_id >= 0 && !Configs::dataManager->routesRepo->HasRouteProfile(group->route_id))
            return ServiceError{404, QStringLiteral("not_found"), QStringLiteral("Unknown routing profile %1").arg(group->route_id)};
        if (group->import_sub_route && group->url.isEmpty())
            return BadRequest(QStringLiteral("Only a subscription group can import its routing profile"));

        auto refusal = Add(group);
        if (!refusal && groupId != nullptr) *groupId = group->id;
        return refusal;
    }

    std::optional<ServiceError> Add(const GroupPointer &group) {
        ENGINE_CHECK_MAIN_THREAD();
        if (!Configs::dataManager->groupsRepo->AddGroup(group)) return notSaved(QStringLiteral("Could not save the group"));
        EngineEvents::GroupsChanged();
        return std::nullopt;
    }

    std::optional<ServiceError> Save(const GroupPointer &group, bool restartNeeded) {
        ENGINE_CHECK_MAIN_THREAD();
        if (!Configs::dataManager->groupsRepo->Save(group))
            return ServiceError{404, QStringLiteral("not_found"), QStringLiteral("Group %1 was deleted meanwhile").arg(group->id)};
        if (restartNeeded) askForRestart();
        EngineEvents::GroupsChanged();
        return std::nullopt;
    }

    std::optional<ServiceError> Update(int groupId, const UpdateDone &done) {
        ENGINE_CHECK_MAIN_THREAD();
        const auto group = Configs::dataManager->groupsRepo->GetGroup(groupId);
        if (!group) return UnknownGroup(groupId);
        if (group->url.isEmpty()) return conflict(QStringLiteral("not_subscription"), QStringLiteral("The group has no subscription"));
        if (group->archive) return ArchivedGroup();
        Subscription::updater()->RefreshWithOutcome(groupId, Subscription::Surface::Log, [done](const UpdateOutcome &outcome) {
            if (done) AnswerLater([done, outcome] { done(outcome); });
        });
        return std::nullopt;
    }

    QList<int> UpdateAll(const UpdateAllDone &done) {
        ENGINE_CHECK_MAIN_THREAD();
        QList<int> ids;
        for (const auto &group : groupsWithTab())
            if (!group->url.isEmpty() && !group->archive) ids << group->id;
        if (ids.isEmpty() && done) AnswerLater([done] { done({}); });

        const auto round = std::make_shared<UpdateRound>(QList<UpdateOutcome>(ids.size()), ids.size(), done);
        for (qsizetype place = 0; place < ids.size(); ++place)
            Subscription::updater()->RefreshWithOutcome(ids[place], Subscription::Surface::Log, [round, place](const UpdateOutcome &outcome) {
                AnswerLater([round, place, outcome] { round->arrived(place, outcome); });
            });
        return ids;
    }

    std::optional<ServiceError> CheckDelete(int groupId) {
        ENGINE_CHECK_MAIN_THREAD();
        const auto group = Configs::dataManager->groupsRepo->GetGroup(groupId);
        if (!group) return UnknownGroup(groupId);
        if (groupsWithTab() == QList{group}) return conflict(QStringLiteral("last_group"), QStringLiteral("FenOsa needs at least one group"));
        if (Subscription::updater()->IsBusy(groupId)) return conflict(QStringLiteral("busy"), QStringLiteral("The group's subscription is updating"));
        return std::nullopt;
    }

    std::optional<ServiceError> Delete(int groupId) {
        ENGINE_CHECK_MAIN_THREAD();
        if (auto refusal = CheckDelete(groupId)) return refusal;
        auto &data = *Configs::dataManager;

        // All that has to be asked while the group is still there.
        const auto group = data.groupsRepo->GetGroup(groupId);
        const auto profiles = group->Profiles();
        const bool inUse = std::ranges::any_of(profiles, &Session::RunningUses);
        const int instead = groupInsteadOf(groupId);

        if (!data.groupsRepo->DeleteGroup(groupId)) return notSaved(QStringLiteral("Could not delete the group"));
        if (const auto routes = data.routesRepo->OwnedBy(groupId); !routes.isEmpty()) {
            data.routesRepo->DeleteRouteProfiles(routes);
            LogForUser(QStringLiteral("[Groups] %1: deleted the routing profile(s) its subscription provided").arg(group->name));
        }
        // A profile that was stopped for this would otherwise be started again later.
        if (const int resumed = Lifecycle::ResumeTargetId(); profiles.contains(resumed)) Lifecycle::ForgetResumeTarget(resumed);
        if (data.settingsRepo->current_group == groupId) {
            data.settingsRepo->current_group = instead;
            data.settingsRepo->Save();
        }
        if (inUse) askForRestart();
        EngineEvents::GroupsChanged();
        return std::nullopt;
    }
}
