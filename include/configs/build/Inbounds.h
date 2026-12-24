// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/build/Draft.h"

namespace Configs::Building {
    // Writes the listeners: the local proxy, Tun, DNS and those the user has added.
    void WriteInbounds(Draft &draft);
} // namespace Configs::Building
