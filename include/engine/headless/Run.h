// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/startup/LaunchMode.h"

namespace Headless {
    // The program without a window: runs until it is told to stop, or answers one question about a data folder. Returns the exit
    // code, see Engine::ExitCode.
    int run(int argc, char **argv, const Fenosa::Launch &launch);
} // namespace Headless
