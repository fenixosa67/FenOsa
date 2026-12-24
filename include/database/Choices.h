// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <QStringList>

// The values that some settings choose from. The numbers and the texts are saved, so neither may change.
namespace Configs {
    // Stands for "no profile" where the last one used is saved.
    constexpr int NoProfileId = -1919;

    enum class SpeedTest { Full = 0, Download = 1, Upload = 2, SimpleDownload = 3 };

    // Where the public files of GitHub are downloaded from: its own server or a jsDelivr one.
    enum class Mirror { GitHub = 0, Cloudflare = 1, GCore = 2, Quantil = 3, Fastly = 4, Cdn = 5 };

    // Which VLESS servers Xray connects to; sing-box takes the rest.
    enum class XrayVless { XhttpOnly = 0, XhttpAndReality = 1, All = 2 };

    // Of the addresses of a site. The first one leaves it to the core.
    inline const QStringList DomainStrategies{"", "ipv4_only", "ipv6_only", "prefer_ipv4", "prefer_ipv6"};
    inline const QStringList XrayLogLevels{"debug", "info", "warning", "error", "none"};
    // The user's own tray icons: disconnected, system proxy, connected, Tun Mode.
    inline const QStringList IconFiles{"Off.png", "Proxy.png", "FenOsa.png", "Tun.png"};
}
