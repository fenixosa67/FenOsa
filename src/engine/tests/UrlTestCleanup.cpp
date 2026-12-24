// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/tests/UrlTestCleanup.h"

#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/engine/EngineText.h"
#include "include/engine/services/ProfileService.h"

namespace Engine::Measuring {
    QList<int> InAutoClearedGroups(const TestedProfiles &tested) {
        QList<int> ids;
        for (const auto &[gid, profiles] : tested.asKeyValueRange()) {
            const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
            if (group != nullptr && group->auto_clear_unavailable) ids << profiles;
        }
        return ids;
    }

    void CleanUpAfterUrlTest(const QList<int> &clearable, int offline) {
        // RemoveUnavailable takes an empty list for the whole group that is open.
        if (!clearable.isEmpty()) {
            LogForUser("URL test finished, clearing unavailable profiles...");
            runOnUiThread([clearable] { ProfileService::RemoveUnavailable(clearable); });
        }
        if (offline > 0) {
            LogForUser(EngineText::tr("%n profile(s) could not be tested because the network was unavailable.", nullptr, offline));
        }
    }
}
