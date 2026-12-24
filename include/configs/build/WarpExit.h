// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

#include "include/configs/ExitThrough.h"
#include "include/configs/build/Draft.h"

namespace Configs::Building {
    // What the settings say traffic leaves through.
    ExitThrough CurrentExit();

    // The profile of the exit; null when traffic leaves through the server itself, or, with a reason
    // in `error`, when the exit is not set up.
    ProfilePtr ExitProfile(QString *error = nullptr);
    QString ExitProblem();
} // namespace Configs::Building
