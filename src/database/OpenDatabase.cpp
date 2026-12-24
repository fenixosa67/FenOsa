// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/DatabaseManager.h"

#include "include/database/GroupsRepo.h"
#include "include/database/RoutesRepo.h"

#include <QObject>

namespace Configs {
    namespace {
        // There is always a group for new servers, and one that is open.
        void ensureGroup(DatabaseManager &data) {
            if (data.groupsRepo->GetAllGroupIds().empty()) {
                auto group = GroupsRepo::NewGroup();
                group->name = QObject::tr("Default");
                data.groupsRepo->AddGroup(group);
            }
            if (data.groupsRepo->CurrentGroup() != nullptr) return;
            const auto shown = data.groupsRepo->GetGroupsTabOrder();
            if (shown.isEmpty()) return;
            data.settingsRepo->current_group = shown.first();
            data.settingsRepo->Save();
        }

        void ensureRouting(DatabaseManager &data) {
            if (!data.routesRepo->GetAllRouteProfileIds().empty()) return;
            auto route = RouteProfile::GetDefaultChain();
            data.routesRepo->AddRouteProfile(route);
        }
    }

    void OpenDatabase(const std::string &path) {
        dataManager = new DatabaseManager(path); // lives as long as the program
        ensureGroup(*dataManager);
        ensureRouting(*dataManager);
    }
}
