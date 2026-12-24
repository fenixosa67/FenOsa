// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

#include "include/configs/common/xrayStreamSetting.h"
#include "include/database/entities/RuleSets.h"

// Names under which the parts of a generated configuration refer to each other. The core sees
// them, the statistics and saved raw routes rely on them, so they never change.
namespace Configs::Building::Tag {
    // Ways out.
    inline const QString Proxy = QStringLiteral("proxy");
    inline const QString Direct = QStringLiteral("direct");
    inline const QString WarpBypass = QStringLiteral("warp-bypass");
    inline const QString LayerThreeDirect = QStringLiteral("l3-direct");

    // DNS servers.
    inline const QString DnsRemote = QStringLiteral("dns-remote");
    inline const QString DnsDirect = QStringLiteral("dns-direct");
    inline const QString DnsLocal = QStringLiteral("dns-local");
    inline const QString DnsFake = QStringLiteral("dns-fake");
    inline const QString DnsTailscale = QStringLiteral("dns-tailscale");
    inline const QString DnsHosts = QStringLiteral("dns-hosts");
    inline const QString DnsVpnPrefix = QStringLiteral("dns-vpn");
    inline const QString DnsEchPrefix = QStringLiteral("dns-ech");

    // Ways in.
    inline const QString DnsIn = QStringLiteral("dns-in");
    inline const QString DnsSystem = QStringLiteral("dns-system");
    inline const QString MixedIn = QStringLiteral("mixed-in");
    inline const QString TunIn = QStringLiteral("tun-in");
    inline const QString XrayFullConfigIn = QString(XrayFullConfigBridgeTag);

    // Rule sets.
    inline const QString AdblockSet = QString(adblockRuleSetTag);
    inline const QString PrivateRangesSet = QStringLiteral("fenosa-private-ranges");

    // Prefixes of the hops of a chain, by what the chain is for.
    inline const QString MainChain = QStringLiteral("config");
    inline const QString RouteChain = QStringLiteral("route");
    inline const QString AuxEndpoint = QStringLiteral("aux");
    inline const QString PoolChain = QStringLiteral("pool");
    inline const QString SelectorUpstream = QStringLiteral("upstream");
    inline const QString ChainSelector = QStringLiteral("auto-selector");
    inline const QString TestChain = QStringLiteral("proxy");
    inline const QString TestXrayFull = QStringLiteral("xrayfull");
    inline const QString Bridge = QStringLiteral("bridge");

    inline QString hop(const QString &prefix, int index) { return prefix + u'-' + QString::number(index); }
} // namespace Configs::Building::Tag
