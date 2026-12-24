// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/IpListsRepo.h"

namespace Configs {
    IpListsRepo::IpListsRepo(Database &database) : db(database) {
        openTables();
    }

    // Also in a new database: a restored backup may bring lists along.
    void IpListsRepo::openTables() {
        db.ensureTable("ip_lists", {{"id", "INTEGER PRIMARY KEY"},
                                    {"name", "TEXT NOT NULL DEFAULT ''"},
                                    {"related_test_id", "INTEGER NOT NULL DEFAULT -1"},
                                    {"role", "INTEGER NOT NULL DEFAULT 0"},
                                    {"source_kind", "INTEGER NOT NULL DEFAULT 0"},
                                    {"source", "TEXT NOT NULL DEFAULT ''"},
                                    {"auto_update", "INTEGER NOT NULL DEFAULT 0"},
                                    {"update_interval", "INTEGER NOT NULL DEFAULT 1440"},
                                    {"last_update", "INTEGER NOT NULL DEFAULT 0"},
                                    {"last_error", "TEXT NOT NULL DEFAULT ''"},
                                    {"sort_order", "INTEGER NOT NULL DEFAULT 0"},
                                    {"entries_generation", "INTEGER NOT NULL DEFAULT 0"},
                                    {"created_at", "INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))"},
                                    {"updated_at", "INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))"}});

        // The first versions had no generations, and a primary key cannot be changed.
        const auto old = db.query("SELECT COUNT(*) > 0 AND SUM(name = 'generation') = 0 FROM pragma_table_info('ip_list_entries')");
        const bool withoutGenerations = old && old->executeStep() && old->getColumn(0).getInt() != 0;
        if (old) old->reset();
        db.transaction("address lists", [&] {
            if (withoutGenerations) db.execThrow("ALTER TABLE ip_list_entries RENAME TO ip_list_entries_legacy");
            db.ensureTable("ip_list_entries", {{"ip_list_id", "INTEGER NOT NULL"},
                                               {"generation", "INTEGER NOT NULL DEFAULT 0"},
                                               {"entry_order", "INTEGER NOT NULL"},
                                               {"cidr", "TEXT NOT NULL"},
                                               {"port", "INTEGER NOT NULL DEFAULT 0"},
                                               {"latency_ms", "INTEGER NOT NULL DEFAULT 0"},
                                               {"loss_pct", "INTEGER"}},
                           "PRIMARY KEY (ip_list_id, generation, entry_order), "
                           "FOREIGN KEY (ip_list_id) REFERENCES ip_lists(id) ON DELETE CASCADE",
                           "WITHOUT ROWID");
            if (withoutGenerations) {
                db.execThrow("INSERT INTO ip_list_entries (ip_list_id, entry_order, cidr, port, latency_ms) "
                             "SELECT ip_list_id, MIN(entry_order), cidr, port, latency_ms FROM ip_list_entries_legacy "
                             "GROUP BY ip_list_id, cidr, port");
                db.execThrow("DROP TABLE ip_list_entries_legacy");
            }
            db.execThrow("CREATE UNIQUE INDEX IF NOT EXISTS idx_ip_list_entries_target ON ip_list_entries (ip_list_id, generation, cidr, port)");
            return true;
        });
    }

    std::optional<IpList> IpListsRepo::GetIpListHeader(int id) {
        const std::lock_guard hold(db.WriteMutex());
        const auto row = db.query("SELECT name, role FROM ip_lists WHERE id = ?", id);
        if (!row || !row->executeStep()) return {};
        IpList list{.name = TextOf(*row, 0)};
        if (const int role = row->getColumn(1).getInt(); role > 0 && role <= int(IpList::Role::ScanSnapshot)) list.role = IpList::Role(role);
        return list;
    }

    // Only the entries of the generation named in the row of the list count: others were left by a write that was cut short.
    QList<IpListEntry> IpListsRepo::GetEntries(int id, int limit) {
        const std::lock_guard hold(db.WriteMutex());
        QList<IpListEntry> entries;
        const auto rows = db.query("SELECT cidr, port FROM ip_list_entries e JOIN ip_lists l ON l.id = e.ip_list_id AND "
                                   "l.entries_generation = e.generation WHERE l.id = ? ORDER BY CASE WHEN l.role = 1 THEN latency_ms <= 0 END, "
                                   "CASE WHEN l.role = 1 THEN MAX(COALESCE(loss_pct, 0), 0) END, "
                                   "CASE WHEN l.role = 1 THEN MAX(latency_ms, 0) END, entry_order LIMIT ?", id, limit);
        static_assert(int(IpList::Role::ScanResult) == 1);
        while (rows && rows->executeStep()) entries << IpListEntry{TextOf(*rows, 0), rows->getColumn(1).getInt()};
        return entries;
    }

    std::optional<IpListEntry> IpListsRepo::GetBestEntry(int id) {
        const auto best = GetEntries(id, 1);
        return best.isEmpty() ? std::nullopt : std::optional(best.first());
    }
}
