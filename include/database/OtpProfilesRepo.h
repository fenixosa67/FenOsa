// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/Database.h"
#include "include/database/LiveObjects.h"
#include "include/database/entities/OtpProfile.h"

#include <QList>

#include <memory>
#include <mutex>

namespace Configs {
    // The sources of one-time passwords. Any thread may use it.
    class OtpProfilesRepo {
        Database &db;
        std::mutex lock; // for `live`
        LiveObjects<OtpProfile> live;

        std::shared_ptr<OtpProfile> objectOf(SQLite::Statement &row); // hold the lock
        bool write(const std::shared_ptr<OtpProfile> &profile);

    public:
        explicit OtpProfilesRepo(Database &database);

        static std::shared_ptr<OtpProfile> NewOtpProfile() { return std::make_shared<OtpProfile>(); }

        // Gives the profile its number and the last place in the list. False when nothing was stored.
        bool AddOtpProfile(const std::shared_ptr<OtpProfile> &profile);
        bool Save(const std::shared_ptr<OtpProfile> &profile);
        void DeleteOtpProfile(int id);

        std::shared_ptr<OtpProfile> GetOtpProfile(int id);
        QList<std::shared_ptr<OtpProfile>> GetAllOtpProfiles(); // in the order the user gave them
        void UpdateOtpProfilesOrder(const QList<int> &ids);
    };
}
