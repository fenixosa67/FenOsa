// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/api/remote/RouterViews.hpp"
#include "include/database/DatabaseManager.h"
#include "include/database/RoutesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/EngineControl.h"
#include "include/engine/services/RouteService.h"
#include "include/engine/services/ServiceTypes.h"

#include <QJsonArray>
#include <QStringList>

// The endpoints for the routing profiles.
namespace RemoteApi {
    namespace {
        constexpr int routeWaitSeconds = 30;

        Response unknownRoute(int id) { return Answers::notFound(QStringLiteral("Unknown routing profile %1").arg(id)); }

        bool hasRoute(int id) { return Configs::dataManager->routesRepo->HasRouteProfile(id); }

        QJsonObject wholeRoute(Configs::RouteProfile &route) {
            auto json = Views::route(route);
            const auto detail = Engine::RouteService::DetailJson(route);
            for (auto field = detail.begin(); field != detail.end(); ++field) json[field.key()] = field.value();
            return json;
        }

        Response savedRoute(const Desk &desk, int id, const QStringList &warnings, int status) {
            const auto route = Configs::dataManager->routesRepo->GetRouteProfile(id);
            if (route == nullptr) return Answers::notFound(QStringLiteral("Routing profile %1 was deleted meanwhile").arg(id));
            const QJsonObject answer{
                {"route", wholeRoute(*route)},
                {"warnings", QJsonArray::fromStringList(warnings)},
                {"restart_needed", desk.engine.restartPending()},
            };
            return Response::Ok(answer, status);
        }
    }

    namespace Handlers {
        // ---- Reading and choosing ----

        std::optional<Response> getRoutes(Desk &, const Call &) {
            QJsonArray list;
            for (const auto &route : Configs::dataManager->routesRepo->GetAllRouteProfiles()) {
                if (route != nullptr) list << Views::route(*route);
            }
            return Response::Ok(QJsonObject{{"routes", list}});
        }

        std::optional<Response> getRoute(Desk &, const Call &call) {
            const auto route = Configs::dataManager->routesRepo->GetRouteProfile(call.id);
            return route == nullptr ? unknownRoute(call.id) : Response::Ok(wholeRoute(*route));
        }

        std::optional<Response> getRouteSchema(Desk &, const Call &) { return Response::Ok(Engine::RouteService::SchemaJson()); }

        std::optional<Response> putActiveRoute(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Required);
            const auto id = body.id(QStringLiteral("id"));
            const auto patience = body.patience(true, routeWaitSeconds);
            if (body.failed()) return body.error();
            if (!id) return Answers::badRequest(QStringLiteral("\"id\" is required"));
            if (Configs::dataManager->routesRepo->GetRouteProfile(*id) == nullptr) return unknownRoute(*id);
            if (Configs::dataManager->settingsRepo->current_route_id == *id) return desk.connector.done();
            if (desk.connector.isBusy()) return Answers::connectionBusy();
            return desk.connector.change(patience, call.respond, [&](quint64 serial) { return desk.engine.chooseRoute(*id, false, serial); });
        }

        // ---- Changing them ----
        // Not while a profile starts: its configuration is built from them on another thread.

        std::optional<Response> postRoute(Desk &desk, const Call &call) {
            const BodyReader body(call.request, BodyReader::Body::Required);
            if (body.failed()) return body.error();
            if (desk.connector.isBusy()) return Answers::connectionBusy();
            int id = -1;
            QStringList warnings;
            if (const auto refused = Engine::RouteService::Create(body.object(), &id, &warnings)) return Answers::ofService(*refused);
            desk.feeds.changed(Engine::ChangeTopic::Status);
            return savedRoute(desk, id, warnings, 201);
        }

        std::optional<Response> putRoute(Desk &desk, const Call &call) {
            const BodyReader body(call.request, BodyReader::Body::Required);
            if (body.failed()) return body.error();
            if (!hasRoute(call.id)) return unknownRoute(call.id);
            if (desk.connector.isBusy()) return Answers::connectionBusy();
            QStringList warnings;
            if (const auto refused = Engine::RouteService::Update(call.id, body.object(), &warnings)) return Answers::ofService(*refused);
            desk.feeds.changed(Engine::ChangeTopic::Status);
            return savedRoute(desk, call.id, warnings, 200);
        }

        std::optional<Response> deleteRoute(Desk &desk, const Call &call) {
            const BodyReader body(call.request, BodyReader::Body::Optional);
            if (body.failed()) return body.error();
            if (!hasRoute(call.id)) return unknownRoute(call.id);
            if (desk.connector.isBusy()) return Answers::connectionBusy();
            if (const auto refused = Engine::RouteService::Delete(call.id)) return Answers::ofService(*refused);
            desk.feeds.changed(Engine::ChangeTopic::Status | Engine::ChangeTopic::Groups);
            return Response::Ok(QJsonObject{{"deleted", call.id}, {"restart_needed", desk.engine.restartPending()}});
        }
    }
}
