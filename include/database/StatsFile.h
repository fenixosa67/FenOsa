// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <string>

namespace Configs {
    // Where the statistics are kept: a file of their own next to the main database, so that losing it costs no settings. One that
    // cannot be used, or that the last run found damaged, is put aside under another name first.
    std::string UsableStatsFile(const std::string &mainFile);
}
