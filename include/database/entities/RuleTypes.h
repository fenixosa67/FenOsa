// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QLatin1StringView>
#include <QString>

#include <span>

namespace Configs {
    // Where a rule sends traffic: one of these or, from 0 on, the server profile with that number. Saved.
    enum outboundID {
        proxyID = -1, // the server that is connected
        directID = -2,
        blockID = -3,
        hijackDnsID = -4, // answered by the program's own DNS; only in old profiles, now an action
        warpBypassID = -5,
    };
    QString outboundIDToString(int id);
    outboundID stringToOutboundID(const QString &name); // the proxy for an unknown one

    // Saved as well, so a new one goes to the end. The "simple" ones are the lists of the quick tab.
    enum ruleType {
        custom,
        simpleAddressProxy,
        simpleAddressBypass,
        simpleAddressBlock,
        simpleProcessNameProxy,
        simpleProcessNameBypass,
        simpleProcessNameBlock,
        simpleProcessPathProxy,
        simpleProcessPathBypass,
        simpleProcessPathBlock,
        simpleAddressWarpBypass,
        simpleProcessNameWarpBypass,
        simpleProcessPathWarpBypass,
        endpointPreferredBy, // what an endpoint of the profile takes by its own choice
    };
    // The names that shared profiles and the control API use for the types.
    QString ruleTypeToToken(int type);
    ruleType tokenToRuleType(const QString &token); // `custom` for an unknown one

    // What happens to the lines of a simple list.
    enum simpleAction : int { bypass, block, proxy, warpBypass };
    QString simpleActionToString(simpleAction action);

    // A simple rule holds lines of one kind: conditions of different kinds in one rule would all have to be true at once.
    enum class SimpleKind { Address, ProcessName, ProcessPath };

    struct SimpleType {
        ruleType type;
        SimpleKind kind;
        simpleAction action;
        QLatin1StringView token;
        QLatin1StringView name; // of its rule
    };
    const SimpleType *SimpleTypeOf(int type); // none for a type that is not simple
    const SimpleType &SimpleTypeFor(SimpleKind kind, simpleAction action);
}
