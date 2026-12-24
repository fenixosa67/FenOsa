// FenOsa · 2026-12-23 · GPL-3.0
#include "include/routing/GroupRoute.h"

#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/Lifecycle.h"
#include "include/routing/HappRoute.h"
#include "include/routing/ProvidedRoute.h"
#include "include/routing/ServerVariants.h"
#include "include/routing/SourceRules.h"
#include "include/session/Running.h"

#include <QHash>
#include <QObject>

#include <algorithm>
#include <utility>

namespace Routing {
    namespace {
        // Numbers by name. A name that stands for several is of no use, so it stands for none.
        class UniqueNames {
        public:
            void add(const QString &name, int number) {
                const auto known = numbers.find(name);
                if (known == numbers.end()) numbers.insert(name, number);
                else if (*known != number) *known = -1;
            }
            [[nodiscard]] int find(const QString &name) const { return numbers.value(name, -1); }
            [[nodiscard]] const QHash<QString, int> &all() const { return numbers; }

        private:
            QHash<QString, int> numbers;
        };

        // The servers of the group that each variant is for. They are found by name: a config has nothing else to know them by.
        QList<QList<int>> serversOfVariants(const ServerVariants &offered, const QList<int> &members) {
            UniqueNames servers, places;
            for (const auto &server : Configs::dataManager->profilesRepo->GetProfileBriefs(members)) servers.add(server.name.trimmed(), server.id);
            for (const auto &server : offered.servers) places.add(server.name, server.variant);

            QList<QList<int>> found(offered.variants.size());
            for (auto place = places.all().cbegin(); place != places.all().cend(); ++place) {
                const int server = place.key().isEmpty() ? -1 : servers.find(place.key());
                if (server >= 0 && *place >= 0 && *place < found.size()) found[*place] << server;
            }
            for (auto &ids : found) std::sort(ids.begin(), ids.end());
            return found;
        }

        // All variants in one profile, where each rule knows its servers. Nothing if no server is known.
        RouteReading readVariants(const ServerVariants &offered, const QList<int> &members) {
            const auto servers = serversOfVariants(offered, members);
            RouteReading all;
            all.profile = std::make_shared<Configs::RouteProfile>();
            for (qsizetype i = 0; i < offered.variants.size(); ++i) {
                if (servers[i].isEmpty() || offered.variants[i].isEmpty()) continue;
                const auto one = ReadHappRoute(offered.variants[i]);
                all.taken += one.taken;
                all.skipped += one.skipped;
                if (one.profile == nullptr) continue;
                for (const auto &rule : one.profile->Rules) {
                    rule->providerIds = servers[i];
                    rule->name += QStringLiteral(" #%1").arg(i + 1); // a rule that is switched off is found again by its name
                    all.profile->Rules << rule;
                }
            }
            return all.profile->Rules.isEmpty() ? RouteReading() : all;
        }

        RouteReading readForGroup(int gid, const QString &value) {
            if (const auto variants = ServerVariants::fromText(value)) {
                const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
                return group == nullptr ? RouteReading() : readVariants(*variants, group->Profiles());
            }
            RouteReading reading;
            reading.profile = ReadProvidedRoute(value, &reading.taken, &reading.skipped, &reading.error);
            return reading;
        }

        bool isServerOfGroupStarted(int gid) {
            const int started = Engine::Lifecycle::ResumeTargetId();
            const auto server = started < 0 ? nullptr : Configs::dataManager->profilesRepo->GetProfile(started);
            return server != nullptr && server->gid == gid;
        }

        // One import into one group, on the main thread.
        class GroupRouteImport {
        public:
            GroupRouteImport(std::shared_ptr<Configs::Group> into, RouteReading what) : group(std::move(into)), offered(std::move(what)) {}

            void run() const {
                if (offered.profile == nullptr) {
                    LogForUser(QObject::tr("[Routing] %1: the routing profile the subscription provides was ignored: %2")
                                    .arg(group->name, offered.error));
                    return;
                }
                const auto owned = routes.OwnedBy(group->id);
                const auto present = owned.isEmpty() ? nullptr : routes.GetRouteProfile(owned.first());
                if (present == nullptr) create();
                else update(*present);
            }

        private:
            void create() const {
                const auto &route = offered.profile;
                route->id = -1;
                route->source_gid = group->id;
                for (const auto &rule : route->Rules) rule->remote = true;
                takeOverListsOfUser(*route);
                if (route->name.isEmpty()) route->name = QObject::tr("%1 routing").arg(group->name);
                if (!routes.AddRouteProfile(route)) return;
                choose(route->id);
                Engine::EngineEvents::RoutesChanged();
                LogForUser(QObject::tr("[Routing] %1: created the routing profile \"%2\" from the subscription (%3)")
                                .arg(group->name, route->name, counts()));
                const int running = Session::RunningRouteId();
                if (running >= 0 && running != Session::RouteOfGroup(group->id) && isServerOfGroupStarted(group->id))
                    Engine::EngineEvents::RoutingRestartNeeded();
            }

            // The group had the common profile until now, and what the user has listed there is to hold for it as before. It comes after
            // the rules of the provider: one that says "directly" then holds for the listed apps as well. Only the list «Без VPN» works
            // before them, see FenosaRouting::workingOrder().
            void takeOverListsOfUser(Configs::RouteProfile &route) const {
                const auto base = routes.GetRouteProfile(Session::RouteOfGroup(group->id));
                if (base == nullptr || base->isRaw || base->isRemote || base->source_gid >= 0) return;
                for (const auto &rule : base->Rules)
                    if (!rule->remote && rule->name.startsWith(QLatin1String("FenOsa / ")))
                        route.Rules << std::make_shared<Configs::RouteRule>(*rule);
                const int rest = base->defaultOutboundID;
                if (rest == Configs::directID || rest == Configs::proxyID) route.defaultOutboundID = rest;
            }

            // For the group, unless the user has chosen a profile for it.
            void choose(int routeId) const {
                if (group->route_id >= 0 && routes.HasRouteProfile(group->route_id)) return;
                group->route_id = routeId;
                Configs::dataManager->groupsRepo->Save(group);
                Engine::EngineEvents::GroupsChanged();
            }

            // The default outbound stays: whether the rest goes through the proxy is for the user to say.
            void update(const Configs::RouteProfile &present) const {
                const auto route = std::make_shared<Configs::RouteProfile>(present);
                ReplaceSourceRules(*route, *offered.profile);
                if (SameRouting(*route, present)) return;
                routes.Save(route);
                Engine::EngineEvents::RoutesChanged();
                LogForUser(QObject::tr("[Routing] %1: updated the routing profile \"%2\" from the subscription (%3)")
                                .arg(group->name, route->name, counts()));
                if (route->id == Session::RunningRouteId()) Engine::EngineEvents::RoutingRestartNeeded();
            }

            [[nodiscard]] QString counts() const {
                if (offered.skipped > 0) return QObject::tr("%1 entries, %2 skipped").arg(offered.taken).arg(offered.skipped);
                return QObject::tr("%1 entries").arg(offered.taken);
            }

            std::shared_ptr<Configs::Group> group;
            RouteReading offered;
            Configs::RoutesRepo &routes = *Configs::dataManager->routesRepo;
        };
    }

    void ImportForGroup(int gid, const QString &value) {
        const auto offered = readForGroup(gid, value);
        if (offered.profile == nullptr && offered.error.isEmpty()) return;
        // The live objects and the locks of the editors belong to the main thread.
        runOnUiThread([gid, offered] {
            const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
            if (group != nullptr && group->import_sub_route) GroupRouteImport(group, offered).run();
        });
    }
}
