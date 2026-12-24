// FenOsa · 2026-12-23 · GPL-3.0
#include "include/session/Running.h"

#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/RoutesRepo.h"

#include <mutex>
#include <utility>

namespace Session {
    namespace {
        std::mutex lock;
        Running now;

        thread_local int building = -1;
    }

    void SetRunning(const Running &running) {
        const std::lock_guard hold(lock);
        now = running;
    }

    void ClearRunning() { SetRunning({}); }

    bool RunningUses(int profileId) {
        const std::lock_guard hold(lock);
        return profileId >= 0 && now.profiles.contains(profileId);
    }

    int RunningRouteId() {
        const std::lock_guard hold(lock);
        return now.routeId;
    }

    int RouteOr(int wantedRouteId) {
        const auto &data = *Configs::dataManager;
        return wantedRouteId >= 0 && data.routesRepo->HasRouteProfile(wantedRouteId) ? wantedRouteId : data.settingsRepo->current_route_id;
    }

    int RouteOfGroup(int groupId) {
        const auto group = groupId < 0 ? nullptr : Configs::dataManager->groupsRepo->GetGroup(groupId);
        return RouteOr(group == nullptr ? -1 : group->route_id);
    }

    int ActiveRouteId() {
        if (building >= 0) return building;
        const int running = RunningRouteId();
        return running >= 0 ? running : Configs::dataManager->settingsRepo->current_route_id;
    }

    BuildingWith::BuildingWith(int routeId) : before(std::exchange(building, routeId)) {}
    BuildingWith::~BuildingWith() { building = before; }
}
