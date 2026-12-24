// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

#include "include/configs/build/Draft.h"

namespace Configs::Building {
    // The first step of a build: finds out what the server and the routing set need from each other,
    // before anything is written. Returns what makes the build impossible, or nothing.
    [[nodiscard]] QString Survey(Draft &draft);
} // namespace Configs::Building
