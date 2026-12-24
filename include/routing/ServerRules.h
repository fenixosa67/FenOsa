// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/RouteProfile.h"

#include <memory>

namespace Routing {
    // The profile as it applies to one server: the rules that its subscription brought for other servers are switched off, and keep
    // their places. Everything that is built for a server, DNS as well as routing, has to start from this.
    std::shared_ptr<Configs::RouteProfile> ForServer(std::shared_ptr<Configs::RouteProfile> profile, int serverId);
}
