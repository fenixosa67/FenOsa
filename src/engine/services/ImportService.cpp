// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/ImportService.h"

#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/services/ServiceAnswers.h"

namespace Engine::ImportService {
    std::optional<ServiceError> CheckTarget(int groupId) {
        ENGINE_CHECK_MAIN_THREAD();
        const auto group = Configs::dataManager->groupsRepo->GetGroup(groupId);
        if (!group) return UnknownGroup(groupId);
        if (group->archive) return ArchivedGroup();
        return std::nullopt;
    }

    std::optional<ServiceError> Import(const Request &request, const Done &done, int *groupId) {
        ENGINE_CHECK_MAIN_THREAD();
        const bool fromUrl = request.source == Source::Url;
        const auto payload = request.payload.trimmed();
        if (payload.isEmpty()) return BadRequest(QStringLiteral("Nothing to import"));
        if (fromUrl && !IsWebUrl(payload)) return BadRequest(QStringLiteral("Only http and https URLs can be imported"));

        const int target = request.groupId < 0 ? Configs::dataManager->settingsRepo->current_group : request.groupId;
        if (groupId != nullptr) *groupId = target;
        if (auto refusal = CheckTarget(target)) return refusal;

        const auto import = fromUrl ? &Subscription::GroupUpdater::ImportUrlTo : &Subscription::GroupUpdater::ImportTextTo;
        (Subscription::updater()->*import)(target, payload, [done, target](const Subscription::UpdateOutcome &outcome) {
            // One with problems is in the log already.
            if (outcome.ok() && !outcome.report.hasProblems())
                LogForUser(QStringLiteral("[Import] %1 profile(s) into group %2").arg(outcome.addedIds.size()).arg(target));
            if (done) AnswerLater([done, outcome] { done(outcome); });
        });
        return std::nullopt;
    }
}
