// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

#include "include/configs/build/Draft.h"

namespace Configs::Building {
    // Writes the rules and their rule sets. Comes after the outbounds, which decide what the tunnels
    // are called. Returns what is wrong, or nothing.
    [[nodiscard]] QString WriteRoute(Draft &draft);
} // namespace Configs::Building
