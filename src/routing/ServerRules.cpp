// FenOsa · 2026-12-23 · GPL-3.0
#include "include/routing/ServerRules.h"

namespace Routing {
    std::shared_ptr<Configs::RouteProfile> ForServer(std::shared_ptr<Configs::RouteProfile> profile, int serverId) {
        if (profile == nullptr || profile->source_gid < 0) return profile;
        auto own = std::make_shared<Configs::RouteProfile>(*profile);
        for (const auto &rule : own->Rules) {
            const auto &servers = rule->providerIds;
            if (!servers.isEmpty() && !servers.contains(serverId)) rule->disabled = true;
        }
        return own;
    }
}
