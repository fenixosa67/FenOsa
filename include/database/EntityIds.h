// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <optional>
#include <string>

namespace Configs {
    class Database;

    // Every kind of record has a counter of its own in the only row of entity_ids, so a number never comes back, not even when
    // its record is gone. Call before the repositories open their tables.
    void PrepareEntityIds(Database &db);

    // The first of `count` new numbers in a row; none after a failure, which the user is told about.
    std::optional<int> TakeIds(Database &db, const std::string &counter, int count = 1);
}
