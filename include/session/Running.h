// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/RouteRuleOrigin.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>

// What the running configuration was made from, and which routing applies where.
namespace Session {
    // Which rule and which server the core's names of its rules and outbounds stand for.
    struct RuleNames {
        QList<Configs::RouteRuleOrigin> origins;
        QHash<QString, QString> outboundNames;
        QMap<QString, int> vpnEndpointProfiles;
    };

    struct Running {
        // Every profile in use, not only the started one: the hops of its chain, the servers of its group and of the routing
        // rules, the members of an auto-selector.
        QSet<int> profiles;
        int routeId = -1; // of the routing profile; -1 for a ready-made configuration, which has none
        RuleNames ruleNames;
    };

    // From any thread.
    void SetRunning(const Running &running);
    void ClearRunning();
    bool RunningUses(int profileId);
    int RunningRouteId(); // -1 also when nothing runs

    // The routing profile that a group asked for, if there still is one, else the one for all servers.
    int RouteOr(int wantedRouteId);
    int RouteOfGroup(int groupId);

    // The routing profile that applies now: the one being built with on this thread, else the running one, else the one for all
    // servers. What the user has chosen for all servers is current_route_id in the settings.
    int ActiveRouteId();

    // While one exists, ActiveRouteId() on this thread is the given one, so everything that takes part in the build follows it.
    class BuildingWith {
    public:
        explicit BuildingWith(int routeId);
        ~BuildingWith();
        Q_DISABLE_COPY_MOVE(BuildingWith)

    private:
        int before;
    };
}
