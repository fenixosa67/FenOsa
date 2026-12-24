// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QSet>

namespace Configs::Building {
    // The servers of the list that the core would refuse. Asks about several at a time.
    QSet<int> InvalidServers(const QList<int> &ids);
} // namespace Configs::Building
