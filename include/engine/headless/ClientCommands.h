// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Overlay.hpp"

#include <QDir>

namespace Headless {
    // The questions of the command line to a program that is already running. Each prints the answer on stdout and everything
    // else on stderr, and returns the exit code. They never create or lock anything.

    // --health: the most important fields, as JSON on one line. 0: everything works, 1: it does not or not yet, 2: nobody has
    // answered. Docker asks this every now and then.
    int printHealth(const QDir &dataFolder);

    // --print-connection: where the API is and where its key lies, as shell commands that set the variables of fenosactl. 0, or 2
    // when one of them is not known. When nobody has answered yet, both follow from the options (overlay).
    int printConnection(const QDir &dataFolder, const RemoteApi::Overlay &overlay);
} // namespace Headless
