// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QtGlobal>

#ifdef Q_OS_UNIX
#include <QString>
#include <QStringList>

#include <sys/types.h>

namespace Headless {
    // Who can write to a folder. The data folder holds the settings, and these name programs that we start: whoever can change
    // them has our rights.
    struct FolderOwners {
        int error = 0; // errno, when the folder cannot be looked at; then nothing else is known
        bool isFolder = false;
        uid_t owner = 0;
        QStringList openings{}; // why somebody besides the owner can change it, as parts of a sentence

        static FolderOwners of(const QString &path);
    };
} // namespace Headless
#endif
