// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/RuleTypes.h"

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        constexpr std::pair<int, QLatin1StringView> outboundNames[] = {
            {proxyID, "proxy"_L1},
            {directID, "direct"_L1},
            {blockID, "block"_L1},
            {warpBypassID, "warp-bypass"_L1},
        };

        constexpr auto endpointToken = "endpoint_preferred_by"_L1;

        using enum SimpleKind;
        // In the order in which the lists take effect when they are new.
        constexpr SimpleType simpleTypes[] = {
            {simpleAddressProxy, Address, proxy, "simple_address_proxy"_L1, "Simple Address Proxy"_L1},
            {simpleAddressBypass, Address, bypass, "simple_address_bypass"_L1, "Simple Address Bypass"_L1},
            {simpleAddressBlock, Address, block, "simple_address_block"_L1, "Simple Address Block"_L1},
            {simpleProcessNameProxy, ProcessName, proxy, "simple_process_name_proxy"_L1, "Simple Process Name Proxy"_L1},
            {simpleProcessNameBypass, ProcessName, bypass, "simple_process_name_bypass"_L1, "Simple Process Name Bypass"_L1},
            {simpleProcessNameBlock, ProcessName, block, "simple_process_name_block"_L1, "Simple Process Name Block"_L1},
            {simpleProcessPathProxy, ProcessPath, proxy, "simple_process_path_proxy"_L1, "Simple Process Path Proxy"_L1},
            {simpleProcessPathBypass, ProcessPath, bypass, "simple_process_path_bypass"_L1, "Simple Process Path Bypass"_L1},
            {simpleProcessPathBlock, ProcessPath, block, "simple_process_path_block"_L1, "Simple Process Path Block"_L1},
            {simpleAddressWarpBypass, Address, warpBypass, "simple_address_warp_bypass"_L1, "Simple Address Warp-bypass"_L1},
            {simpleProcessNameWarpBypass, ProcessName, warpBypass, "simple_process_name_warp_bypass"_L1, "Simple Process Name Warp-bypass"_L1},
            {simpleProcessPathWarpBypass, ProcessPath, warpBypass, "simple_process_path_warp_bypass"_L1, "Simple Process Path Warp-bypass"_L1},
        };

        template<typename Matches>
        const SimpleType *findSimple(Matches &&matches) {
            const auto found = std::ranges::find_if(simpleTypes, matches);
            return found == std::end(simpleTypes) ? nullptr : &*found;
        }
    }

    QString outboundIDToString(int id) {
        const auto found = std::ranges::find(outboundNames, id, &std::pair<int, QLatin1StringView>::first);
        return found == std::end(outboundNames) ? u"unknown"_s : QString(found->second);
    }

    outboundID stringToOutboundID(const QString &name) {
        const auto found = std::ranges::find_if(outboundNames, [&name](const auto &known) { return known.second == name; });
        return found == std::end(outboundNames) ? proxyID : static_cast<outboundID>(found->first);
    }

    QString ruleTypeToToken(int type) {
        if (type == endpointPreferredBy) return endpointToken;
        const auto *simple = SimpleTypeOf(type);
        return simple ? QString(simple->token) : u"custom"_s;
    }

    ruleType tokenToRuleType(const QString &token) {
        if (token == endpointToken) return endpointPreferredBy;
        const auto *simple = findSimple([&token](const SimpleType &known) { return known.token == token; });
        return simple ? simple->type : custom;
    }

    QString simpleActionToString(simpleAction action) {
        switch (action) {
            case bypass: return u"direct"_s;
            case block: return u"block"_s;
            case proxy: return u"proxy"_s;
            case warpBypass: return u"warp-bypass"_s;
        }
        return u"invalid"_s;
    }

    const SimpleType *SimpleTypeOf(int type) {
        return findSimple([type](const SimpleType &known) { return known.type == type; });
    }

    const SimpleType &SimpleTypeFor(SimpleKind kind, simpleAction action) {
        const auto *found = findSimple([=](const SimpleType &known) { return known.kind == kind && known.action == action; });
        return found ? *found : SimpleTypeFor(kind, block);
    }
}
