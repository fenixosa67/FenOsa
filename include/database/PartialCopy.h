// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/BackupParts.h"

#include <QStringList>

#include <string>

namespace Configs {
    class Database;

    // Writes a copy of the database to a new file. Nothing of the parts left out and of the settings named in `withoutSettings`
    // gets there. Throws.
    void SaveParts(Database &data, const std::string &path, const BackupParts &parts, const QStringList &withoutSettings = {});

    // Replaces parts of the database with those of a copy, which may come from another version: columns that only one of the two
    // has are passed over. The settings named in `keptSettings` stay as they are. Either all of it happens or nothing, and then
    // it throws. Returns how many routing rules had to be left out.
    int RestoreParts(Database &data, const std::string &path, const BackupParts &parts, const QStringList &keptSettings = {});
}
