// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

namespace Configs {
    // What a backup holds, or what is to be taken from it.
    struct BackupParts {
        bool profiles = false; // servers and subscriptions
        bool routes = false;
        bool settings = false;
        bool otp = false;
        bool ipLists = false;
        bool icons = false; // files in a folder, not rows of the database

        [[nodiscard]] bool anyDb() const { return profiles || routes || settings || otp || ipLists; }
        [[nodiscard]] bool any() const { return anyDb() || icons; }
    };
}
