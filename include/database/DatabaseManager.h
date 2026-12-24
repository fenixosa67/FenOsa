// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/Database.h"
#include "include/database/SettingsRepo.h"

#include <memory>
#include <string>

namespace Configs {
    class GroupsRepo;
    class IpListsRepo;
    class MarkersRepo;
    class OtpProfilesRepo;
    class ProfilesRepo;
    class RoutesRepo;
    class TrafficStatsRepo;

    // All that the program remembers. One object, made at the start and never destroyed.
    class DatabaseManager {
        Database db;
        Database statsDb;
        // The same file as `db`. Address lists are written in long transactions, which must not take in what the others write.

    public:
        explicit DatabaseManager(const std::string &path);
        ~DatabaseManager();
        DatabaseManager(const DatabaseManager &) = delete;
        DatabaseManager &operator=(const DatabaseManager &) = delete;

        std::unique_ptr<ProfilesRepo> profilesRepo;
        std::unique_ptr<GroupsRepo> groupsRepo;
        std::unique_ptr<RoutesRepo> routesRepo;
        std::unique_ptr<OtpProfilesRepo> otpProfilesRepo;
        std::unique_ptr<SettingsRepo> settingsRepo;
        std::unique_ptr<TrafficStatsRepo> trafficStatsRepo;
        std::unique_ptr<MarkersRepo> markersRepo;
        std::unique_ptr<IpListsRepo> ipListsRepo;

        Database &getDatabase() { return db; }

        // Tidies the files up in the background once the start is over. Call it once.
        void RunDeferredMaintenance();
    };

    inline DatabaseManager *dataManager = nullptr;

    // Opens the database, brings it up to date and fills a new one with what the program needs. Sets dataManager.
    void OpenDatabase(const std::string &path);

    inline SettingsRepo &Settings() { return *dataManager->settingsRepo; }
}
