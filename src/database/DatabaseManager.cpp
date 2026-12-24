// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/DatabaseManager.h"

#include "include/base/Threads.h"
#include "include/database/DataUpgrades.h"
#include "include/database/EntityIds.h"
#include "include/database/GroupsRepo.h"
#include "include/database/IpListsRepo.h"
#include "include/database/MarkersRepo.h"
#include "include/database/OtpProfilesRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/StatsFile.h"
#include "include/database/TrafficStatsRepo.h"

#include <QThread>

#include <chrono>

namespace Configs {
    namespace {
        constexpr std::chrono::seconds StartIsOver{30};
    }

    DatabaseManager::DatabaseManager(const std::string &path)
        : db(path), statsDb(UsableStatsFile(path), true) {
        PrepareEntityIds(db);

        groupsRepo = std::make_unique<GroupsRepo>(db);
        profilesRepo = std::make_unique<ProfilesRepo>(db);
        routesRepo = std::make_unique<RoutesRepo>(db);
        otpProfilesRepo = std::make_unique<OtpProfilesRepo>(db);
        settingsRepo = std::make_unique<SettingsRepo>(db);
        trafficStatsRepo = std::make_unique<TrafficStatsRepo>(statsDb);
        markersRepo = std::make_unique<MarkersRepo>(db);
        ipListsRepo = std::make_unique<IpListsRepo>(db);

        UpgradeData(*this);
    }

    DatabaseManager::~DatabaseManager() = default; // here the repositories are complete types

    void DatabaseManager::RunDeferredMaintenance() {
        runOnNewThread([this] {
            QThread::sleep(StartIsOver);
            db.RunMaintenance();
            statsDb.RunMaintenance();
        });
    }
}
