// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QString>

#include <optional>

namespace Headless {
    // What one run without a window leaves to the next: <config>/headless-state.json.
    // {"version":1,"resume":{"profile":7,"strikes":1,"armed":true,"armed_at":1790000000},"boot":{"open":true,"unstable":0},
    //  "last_exit":{"code":75,"reason":"SIGHUP","at":1790000000}}
    struct BootRecord {
        static constexpr int kMostStrikes = 3;

        int profile = -1; // the one that a boot connects by itself
        int strikes = 0;  // how often in a row that ended badly
        std::optional<qint64> watchedSince; // seconds since 1970; set while a bad end would be blamed on the profile
        bool bootOpen = false; // the run has not had a steady core yet
        int shakyBoots = 0;    // runs in a row that ended like that
        QJsonObject lastExit;  // empty: not known, or already read

        // A file that is missing or damaged gives an empty record; damage is logged.
        static BootRecord read(const QString &path);
        // A failure is logged.
        void write(const QString &path) const;

        void addStrike();
        void addShakyBoot();
    };
} // namespace Headless
