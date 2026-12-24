// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

// What a run without a window ends with. The service files (systemd, Windows, Docker) decide by these numbers whether to start the
// program again, so a number never changes its meaning. From 64 on they follow sysexits.h where that has a fitting one.
namespace Engine::ExitCode {
    constexpr int Ok = 0;
    constexpr int Fatal = 1;        // for --health: something is wrong
    constexpr int NoInstance = 2;   // a command found no running FenOsa, or got no answer
    constexpr int DataDirOwned = 3; // another FenOsa uses this folder
    constexpr int Usage = 64;
    constexpr int CoreGaveUp = 70;
    constexpr int Stuck = 71;
    constexpr int Restart = 75;     // please start me again
    constexpr int Config = 78;

    // -dump-configs
    constexpr int NoInput = 66;
    constexpr int CantCreate = 73;
    constexpr int IoError = 74;
}
