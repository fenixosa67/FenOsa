// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

namespace Fenosa {
    enum class LaunchMode {
        Window,
        DumpConfigs, // -dump-configs: writes the generated configurations to files
        Headless,
        Client, // --health, --print-connection, --check: looks at a data folder without owning it
    };

    struct Launch {
        LaunchMode mode = LaunchMode::Window;
        bool service = false; // --service: started by Windows as a service
    };

    // Decides what kind of program this start is. Runs before anything of Qt exists, hence the bare arguments. Options may have
    // one or two dashes; FENOSA_HEADLESS set to anything but nothing, 0, false, no or off stands for --headless.
    Launch launchMode(int argc, const char *const *argv);

    // Windows: a program with windows has no console of its own. Uses the one it was started from, except for a stream that
    // already leads to a file or a pipe.
    void useParentConsole();
} // namespace Fenosa
