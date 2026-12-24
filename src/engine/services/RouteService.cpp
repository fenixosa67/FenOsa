// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/RouteService.h"

#include "include/base/Json.h"
#include "include/database/DatabaseManager.h"
#include "include/database/RoutesRepo.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineHost.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/services/FieldReader.h"
#include "include/engine/services/RouteDraft.h"
#include "include/engine/services/RuleJson.h"
#include "include/engine/services/ServiceAnswers.h"
#include "include/session/Running.h"

#include <QJsonArray>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace Engine::RouteService {
    namespace {
        using RoutePtr = std::shared_ptr<Configs::RouteProfile>;

        Configs::RoutesRepo &routes() { return *Configs::dataManager->routesRepo; }

        ServiceError unknownRoute(int id) { return {404, u"not_found"_s, u"Unknown routing profile %1"_s.arg(id)}; }
        ServiceError notSaved() { return {500, u"internal"_s, u"Could not save the routing profile"_s}; }

        void announce(bool concernsActive) {
            if (auto *engine = host(); engine != nullptr && concernsActive) engine->noteRestartNeeded(RestartReason::Routing);
            EngineEvents::RoutesChanged();
        }

        // What a new raw profile starts with.
        QString rawExample() {
            const QJsonObject rule{{"domain_suffix", QJsonArray{u".example.com"_s}}, {"outbound", -2}};
            return QJsonObject2QString({{"rules", QJsonArray{rule}}, {"final", -1}}, false);
        }

        QString kindOf(const Configs::RouteProfile &route) {
            if (route.isRaw) return u"raw"_s;
            return route.isRemote ? u"remote"_s : u"rules"_s;
        }

        std::optional<ServiceError> work(RouteDraft &draft, const QJsonObject &body) {
            if (auto refusal = draft.apply(body)) return refusal;
            return draft.finish();
        }
    }

    QJsonObject SchemaJson() { return RuleJson::Schema(); }

    QJsonObject DetailJson(const Configs::RouteProfile &route) {
        QJsonArray rules;
        for (const auto &rule : route.Rules) rules << RuleJson::Write(*rule);
        const QJsonObject simple{{"proxy", route.GetSimpleRules(Configs::proxy)},
                                 {"direct", route.GetSimpleRules(Configs::bypass)},
                                 {"block", route.GetSimpleRules(Configs::block)},
                                 {"warp_bypass", route.GetSimpleRules(Configs::warpBypass)}};
        return {{"kind", kindOf(route)},
                {"default_outbound", route.defaultOutboundID},
                {"rules", rules},
                {"simple", simple},
                {"raw_route", route.rawRoute},
                {"prevent_modifications", route.preventModifications},
                {"remote_url", route.remoteURL},
                {"auto_update", route.autoUpdate},
                {"remote_updated_at", route.remoteLastUpdate},
                {"endpoints", QListInt2QJsonArray(route.endpointProfileIDs)},
                {"inner_hop_endpoints", QListInt2QJsonArray(route.innerHopEndpointIDs)},
                {"custom_dns", route.customDns},
                // Those for all are what the profile gets when its own ones are switched on.
                {"dns", route.dns.value_or(Configs::RouteDns::Global()).ToJson()}};
    }

    std::optional<ServiceError> Create(const QJsonObject &body, int *routeId, QStringList *warnings) {
        ENGINE_CHECK_MAIN_THREAD();
        FieldReader fields(body);
        const auto kind = fields.text(u"kind"_s).value_or(u"rules"_s);
        const auto name = fields.text(u"name"_s).value_or(QString());
        if (!fields.problem().isEmpty()) return BadRequest(fields.problem());
        if (kind == "remote"_L1) return BadRequest(u"A remote routing profile cannot be created through the API; open its link in FenOsa"_s);
        if (kind != "rules"_L1 && kind != "raw"_L1) return BadRequest(u"\"kind\" must be rules or raw"_s);
        if (name.trimmed().isEmpty()) return BadRequest(u"\"name\" is required and must not be empty"_s);

        const auto route = Configs::RoutesRepo::NewRouteProfile();
        route->isRaw = kind == "raw"_L1;
        if (route->isRaw) route->rawRoute = rawExample();
        RouteDraft draft(route);
        if (auto refusal = work(draft, body)) return refusal;
        if (auto refusal = Add(route)) return refusal;
        if (routeId != nullptr) *routeId = route->id;
        if (warnings != nullptr) *warnings = draft.warnings();
        return std::nullopt;
    }

    std::optional<ServiceError> Update(int routeId, const QJsonObject &body, QStringList *warnings) {
        ENGINE_CHECK_MAIN_THREAD();
        const auto saved = routes().GetRouteProfile(routeId);
        if (saved == nullptr) return unknownRoute(routeId);
        // On a copy: the build and the window use the saved one, and it must not change if the request is refused.
        RouteDraft draft(std::make_shared<Configs::RouteProfile>(*saved));
        if (auto refusal = work(draft, body)) return refusal;
        if (auto refusal = Save(draft.route())) return refusal;
        if (warnings != nullptr) *warnings = draft.warnings();
        return std::nullopt;
    }

    std::optional<ServiceError> Delete(int routeId) {
        ENGINE_CHECK_MAIN_THREAD();
        if (!routes().HasRouteProfile(routeId)) return unknownRoute(routeId);
        if (routes().GetAllRouteProfileIds().size() < 2) {
            return ServiceError{409, u"last_route"_s, u"FenOsa needs at least one routing profile; add another one before deleting this one"_s};
        }
        // Asked before, since another profile becomes the active one with the deletion.
        const bool wasActive = routeId == Session::ActiveRouteId();
        routes().DeleteRouteProfile(routeId);
        announce(wasActive);
        return std::nullopt;
    }

    std::optional<ServiceError> Add(const RoutePtr &route) {
        ENGINE_CHECK_MAIN_THREAD();
        if (!routes().AddRouteProfile(route)) return notSaved();
        announce(false);
        return std::nullopt;
    }

    std::optional<ServiceError> Save(const RoutePtr &route) {
        ENGINE_CHECK_MAIN_THREAD();
        // Saving one that is gone would bring it back.
        if (route == nullptr || !routes().GetAllRouteProfileIds().contains(route->id)) {
            return ServiceError{404, u"not_found"_s, u"The routing profile was deleted meanwhile"_s};
        }
        if (!routes().Save(route)) return notSaved();
        announce(route->id == Session::ActiveRouteId());
        return std::nullopt;
    }
}
