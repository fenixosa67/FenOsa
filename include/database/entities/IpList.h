// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

namespace Configs {
    struct IpListEntry {
        QString cidr; // an address or a network, in its shortest form: "1.2.3.4", "1.2.3.0/24", "2606:4700::/32"
        int port = 0; // 0: none given
    };

    // A named list of addresses. Earlier versions could make such lists; servers and DNS rules may still refer to one.
    struct IpList {
        enum class Role { User = 0, ScanResult = 1, ScanSnapshot = 2 }; // saved as a number

        QString name;
        Role role = Role::User;

        // A snapshot was only the work list of a scan, never something to choose.
        [[nodiscard]] bool IsHidden() const { return role == Role::ScanSnapshot; }
    };
}
