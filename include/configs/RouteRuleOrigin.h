// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

namespace Configs {
    // Where a rule of the generated route section comes from. The core reports rules by number, and
    // this is how the number gets a name again.
    enum class RouteRuleOriginKind {
        ProfileRule,      // a rule of the routing set
        RawRule,          // a rule of a routing set written as JSON
        XrayBridge,       // traffic Xray hands back
        ExtraCore,        // the helper program's own traffic
        SystemDns,        // the listener that stands in for the system resolver
        Sniff,
        Resolve,
        DnsHijack,
        DnsInboundReject,
        AdBlock,
        EndpointGate,     // keeps traffic off an endpoint that is not up yet
        L3Bridge,
        TunnelGate,       // keeps traffic out of a tunnel that has no route for it
        BlockFinal,
    };

    struct RouteRuleOrigin {
        RouteRuleOriginKind kind = RouteRuleOriginKind::ProfileRule;
        int profileRule = -1; // place among the rules of the routing set
        QString name;         // the rule's name; for a gate, the tag of its endpoint
    };
} // namespace Configs
