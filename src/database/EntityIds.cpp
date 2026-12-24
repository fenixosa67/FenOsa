// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/EntityIds.h"

#include "include/database/Database.h"

namespace Configs {
    void PrepareEntityIds(Database &db) {
        constexpr auto counter = "INTEGER NOT NULL DEFAULT 0";
        db.ensureTable("entity_ids", {{"profile_last_id", counter},
                                      {"group_last_id", counter},
                                      {"route_profile_last_id", counter},
                                      {"otp_profile_last_id", counter},
                                      {"ip_list_last_id", counter},
                                      {"ip_scan_last_id", counter}});
        db.exec("INSERT INTO entity_ids (profile_last_id) SELECT 0 WHERE NOT EXISTS (SELECT 1 FROM entity_ids)");
    }

    std::optional<int> TakeIds(Database &db, const std::string &counter, int count) {
        const std::lock_guard hold(db.WriteMutex());
        try {
            const auto taken = db.queryThrow("UPDATE entity_ids SET " + counter + " = " + counter + " + ? RETURNING " + counter, count);
            if (taken->executeStep()) return taken->getColumn(0).getInt() - count + 1;
            NotifyError(counter, DbError{"entity_ids has no row"});
        } catch (const std::exception &e) {
            NotifyError(counter, e);
        }
        return std::nullopt;
    }
}
