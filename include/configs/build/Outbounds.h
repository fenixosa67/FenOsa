// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

#include "include/configs/build/Draft.h"

namespace Configs::Building {
    // Writes every way out: the chosen server with all that is around it, the servers that rules
    // name, the VPN tunnels next to them, and the direct one. Returns what is wrong, or nothing.
    [[nodiscard]] QString WriteOutbounds(Draft &draft);
} // namespace Configs::Building
