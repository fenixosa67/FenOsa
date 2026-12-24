// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QStringList>

namespace Fenosa {
    struct DataFolder;

    // All of these need the folder to be ours: see claimFolder().

    // Starts the log. The one of the last session is moved aside, and its end tells whether that session crashed.
    void startLog(const DataFolder &folder);

    // Makes the folder ready for work and reads the settings; it becomes the current folder. Throws when the database is beyond
    // help. The arguments are kept for a restart.
    void openFolder(const DataFolder &folder, const QStringList &arguments);

    // The thread that looks after the process of the engine.
    void startCoreThread();

    // Linux: Qt's plugins may lie in the folder of the program, those for TLS among them.
    void useBundledPlugins();

    // The program is on its way out: nothing new may be started.
    bool leaving();
} // namespace Fenosa
