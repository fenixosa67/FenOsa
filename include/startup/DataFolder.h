// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QDir>
#include <QString>
#include <QStringList>

namespace Fenosa {
    // Where the settings, the database and the downloads of this copy live. Never next to the program.
    struct DataFolder {
        QDir root;
        QString config; // root/config
        bool own = false; // named after -appdata; false: the user's own settings folder

        // Finds the folder and creates it. A path after -appdata is relative to base.
        static DataFolder choose(const QStringList &arguments, const QDir &base);

        // The name the copy that owns this folder listens under. Every version has to answer to the same one.
        [[nodiscard]] QString channelName() const;
    };
} // namespace Fenosa
