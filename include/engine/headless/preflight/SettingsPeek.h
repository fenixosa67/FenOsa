// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/SettingsValues.h"

#include <QString>

namespace Headless::Preflight {
    // The settings that the checks need, read from the database without leaving a trace, even while a FenOsa uses it.
    struct SettingsPeek {
        enum class Outcome {
            Read,
            NothingSaved, // a database without the table of the settings
            Damaged,      // or not a database at all
            Unreadable,
        };

        Outcome outcome = Outcome::Unreadable;
        QString error;                    // for the last two
        Configs::SettingsValues settings; // the defaults unless Read

        static SettingsPeek into(const QString &databaseFile);
    };
} // namespace Headless::Preflight
