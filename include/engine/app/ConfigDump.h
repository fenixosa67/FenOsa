// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

namespace Engine {
    // FenOsa -dump-configs <folder for the result> -appdata <copy of a data folder>
    // Writes every configuration the program would give to the engine, one file each, and a list of them, manifest.json. What
    // differs from run to run is masked, so the results of two versions can be compared. Needs no window and no engine.
    int RunConfigDump(int argc, char **argv);
} // namespace Engine
