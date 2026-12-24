// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/MarkersRepo.h"

#include "include/database/Database.h"

namespace Configs {
    MarkersRepo::MarkersRepo(Database &database) : db(database) {
        db.ensureTable("markers", {{"key", "TEXT PRIMARY KEY"}, {"marked_at", "INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))"}});
    }

    bool MarkersRepo::IsMarked(const char *marker) const {
        const auto row = db.query("SELECT 1 FROM markers WHERE key = ?", marker);
        return row && row->executeStep();
    }

    void MarkersRepo::Mark(const char *marker) {
        db.exec("INSERT OR IGNORE INTO markers (key) VALUES (?)", marker);
    }
}
