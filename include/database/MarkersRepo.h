// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

namespace Configs {
    class Database;

    // What happened once in the life of a database and is not to happen again. The names are stored, so they never change.
    namespace Markers {
        inline constexpr auto TunPrivateRangesIPv6 = "migration.tun_private_ranges_ipv6";
        inline constexpr auto TorPsiphonLeftovers = "migration.tor_psiphon_leftovers";
        inline constexpr auto SimpleDownload5mb = "migration.simple_dl_url_5mb";
        inline constexpr auto UrlTestTimeout5s = "migration.url_test_timeout_5s";
        inline constexpr auto AutoUpdate5Minutes = "migration.sub_auto_update_5m";
        inline constexpr auto TestParallel20 = "migration.test_concurrent_20";
        inline constexpr auto DesktopShortcutOffered = "asked.desktop_shortcut";
        inline constexpr auto TailscaleStatePerProfile = "migration.tailscale_state_per_profile";
    }

    class MarkersRepo {
        Database &db;

    public:
        explicit MarkersRepo(Database &database);

        [[nodiscard]] bool IsMarked(const char *marker) const;
        void Mark(const char *marker);
    };
}
