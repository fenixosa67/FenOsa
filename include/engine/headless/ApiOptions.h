// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Overlay.hpp"

#include <QString>

namespace Headless {
    class CommandLine;

    // What the command line and the environment say about the FenOsa API. It counts more than the settings and is never saved.
    // Returns what is wrong with it, or nothing.
    QString readApiOptions(const CommandLine &line, RemoteApi::Overlay &overlay);

    // Reads the key file that was named there, if there is one. It has to exist. Before the data folder is claimed, because a
    // mistake here should not disturb anybody. The key stays in the overlay: a pipe can be read only once.
    QString readNamedKey(RemoteApi::Overlay &overlay);

    // The API has been switched off there.
    inline bool isSwitchedOff(const RemoteApi::Overlay &overlay) {
        return !overlay.enabled.value_or(true);
    }
} // namespace Headless
