// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Overlay.hpp"
#include "include/engine/headless/CommandLine.h"
#include "include/startup/DataFolder.h"

#include <QProcessEnvironment>
#include <QString>

// --check: would a start with these options work here?
namespace Headless::Preflight {
    // What a start would work with.
    struct Subject {
        const Options &options;
        const RemoteApi::Overlay &api;
        const Fenosa::DataFolder &folder;
        const QString &folderSource;
        const QProcessEnvironment &env;
    };

    // Looks at everything that a start needs, prints a report on stdout, and returns 0, or 1 when something in it has failed.
    // Changes nothing: it creates no file, opens the database only for reading, and never claims the data folder. That would
    // make a FenOsa that starts at the same moment give up.
    int run(const Subject &subject);
} // namespace Headless::Preflight
