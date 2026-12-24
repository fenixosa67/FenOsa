// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/build/Draft.h"

namespace Configs::Building {
    // Writes what depends on the settings alone: the log, the certificates and the clock.
    void WriteBasics(Draft &draft);
} // namespace Configs::Building
