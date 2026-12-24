// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

namespace Configs {
    // The saved WARP registration has everything the given way of connecting needs: "wireguard",
    // "amnezia" or "masque".
    bool WarpConfigured(const QString &mode);

    // "host", "host:port", "[v6]" or "[v6]:port"; an IPv6 address without brackets has no port.
    void SplitWarpEndpoint(const QString &endpoint, int defaultPort, QString &host, int &port);
} // namespace Configs
