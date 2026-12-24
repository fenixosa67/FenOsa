// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/EndpointSharing.h"
#include "include/database/entities/RouteProfile.h"

namespace Configs {
    struct ImportedRoute {
        std::shared_ptr<RouteProfile> profile; // not saved yet; none on an error
        QString error;
        QString notes;          // what was left out or changed, a line each
        bool onlyRules = false; // an old list of rules, without a name and a default outbound
        int newEndpoints = 0;   // server profiles added for its endpoints or, while counting, those that would be
    };
    // From a link, its base64 or the JSON itself.
    ImportedRoute ImportRoute(const QString &text, SharedEndpoints endpoints);

    struct RemoteRoutes {
        bool isLink = false; // it is such a link, even if there is something wrong with it
        QList<std::shared_ptr<RouteProfile>> profiles; // without rules until their first update
        QString error;
    };
    // fenosa://remoteroute/<base64 of web addresses, a line each>, where "#…" is the name.
    RemoteRoutes ImportRemoteRoutes(const QString &text);
}
