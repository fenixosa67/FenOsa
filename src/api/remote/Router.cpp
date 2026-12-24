// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/Router.hpp"

#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterViews.hpp"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"

namespace RemoteApi {
    Router::Router(Engine::EngineControl *engine, QObject *parent) : QObject(parent), desk(std::make_unique<Desk>(*engine, this)) {}

    Router::~Router() = default;

    QJsonObject Router::statusJson() const { return Views::status(desk->engine); }

    void Router::dispatch(const Request &request, const Responder &respond) {
        if (const auto now = answer(request, respond)) respond(*now);
    }

    std::optional<Response> Router::answer(const Request &request, const Responder &respond) {
        const auto &settings = *Configs::dataManager->settingsRepo;
        // A restore from the window sets noSave, and what is in memory is old then too until FenOsa has restarted.
        if (desk->restarting || (settings.noSave && !settings.prepare_exit)) {
            return Response::Error(503, QStringLiteral("restarting"), QStringLiteral("FenOsa is restarting"));
        }

        bool isKnown = false;
        for (const auto &endpoint : Endpoints()) {
            int id = -1;
            if (!MatchPath(QString(endpoint.path), request.path, id)) continue;
            isKnown = true;
            if (request.method != endpoint.method) continue;

            if (endpoint.access == Access::Admin && !request.admin) return Answers::notAdmin();
            if (request.method != QLatin1String("GET")) { // whatever changes something is told to the user
                LogForUser(tr("[API] %1 %2 from %3").arg(request.method, request.path, request.peer));
                if (settings.prepare_exit) return Answers::exiting();
            }
            return endpoint.handler(*desk, {.request = request, .respond = respond, .id = id});
        }
        if (!isKnown) return Answers::notFound(QStringLiteral("Unknown path %1").arg(request.path));
        return Response::Error(405, QStringLiteral("method_not_allowed"),
                               QStringLiteral("%1 is not allowed on %2").arg(request.method, request.path));
    }
}
