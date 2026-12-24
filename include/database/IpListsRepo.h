// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/Database.h"
#include "include/database/entities/IpList.h"

#include <QList>

#include <optional>

namespace Configs {
    // The lists of addresses that a database has from earlier versions. They are only read. Any thread may use it.
    class IpListsRepo {
        Database &db;

        void openTables();

    public:
        explicit IpListsRepo(Database &database);

        std::optional<IpList> GetIpListHeader(int id);
        // What a scan had found comes best first: the measured before the unmeasured, then by loss, then by latency. All other
        // lists keep their order.
        QList<IpListEntry> GetEntries(int id, int limit = -1);
        std::optional<IpListEntry> GetBestEntry(int id);
    };
}
