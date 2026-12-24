// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterAnswers.hpp"

#include "include/api/remote/Overlay.hpp"
#include "include/engine/services/ServiceTypes.h"

#include <algorithm>
#include <iterator>

namespace RemoteApi::Answers {
    namespace {
        struct StartError {
            Engine::StartOutcome outcome;
            int status;
            const char *code;
            const char *text;
        };

        constexpr StartError startErrors[] = {
            {Engine::StartOutcome::StartFailed, 422, "start_failed", "The core rejected the configuration"}, // the first is for all others
            {Engine::StartOutcome::Exiting, 503, "exiting", "FenOsa is shutting down"},
            {Engine::StartOutcome::NotFound, 404, "not_found", "The profile does not exist"},
            {Engine::StartOutcome::GroupUnavailable, 409, "group_archived", "The profile's group is archived"},
            {Engine::StartOutcome::KillSwitchInactive, 409, "kill_switch_inactive",
             "The kill switch is on but not working, so FenOsa does not start profiles"},
            {Engine::StartOutcome::Superseded, 409, "superseded", "A newer start replaced this one before it ran"},
            {Engine::StartOutcome::CoreUnavailable, 503, "core_unavailable", "FenOsa's core process is not reachable"},
            {Engine::StartOutcome::BuildFailed, 422, "build_failed", "FenOsa could not build the profile's configuration"},
            {Engine::StartOutcome::Busy, 409, "busy", "Another profile is starting or stopping"},
            {Engine::StartOutcome::ExtraCoreBlocked, 409, "kill_switch_blocked", "The kill switch could not allow the profile's extra core"},
            {Engine::StartOutcome::GeoAssetsMissing, 422, "geo_assets_missing", "The profile needs geoip or geosite files that are missing"},
            {Engine::StartOutcome::StrictRouteUnavailable, 422, "strict_route_unavailable", "Windows could not enable strict routing"},
            {Engine::StartOutcome::TunFailed, 422, "tun_failed", "The Tun interface could not be configured"},
        };
    }

    Response badRequest(const QString &message) { return Response::Error(400, QStringLiteral("bad_request"), message); }

    Response notFound(const QString &message) { return Response::Error(404, QStringLiteral("not_found"), message); }

    Response noProfiles() {
        return Response::Error(400, QStringLiteral("no_profiles"), QStringLiteral("The selection matched no profile"));
    }

    Response notAdmin() {
        auto text = QStringLiteral("Management requests are accepted only from this device.");
        if (CurrentOverlay().headless) {
            text += QStringLiteral(" Start FenOsa with --api-admin-lan (or FENOSA_API_ADMIN_LAN=1) to accept them from the local network.");
        }
        return Response::Error(403, QStringLiteral("forbidden"), text);
    }

    Response busy(const QString &message) { return Response::Error(409, QStringLiteral("busy"), message); }

    Response connectionBusy() { return busy(QStringLiteral("A profile is starting or stopping")); }

    Response exiting() { return Response::Error(503, QStringLiteral("exiting"), QStringLiteral("FenOsa is shutting down")); }

    Response internal(const QString &message) { return Response::Error(500, QStringLiteral("internal"), message); }

    Response ofService(const Engine::ServiceError &error) {
        return error.code.isEmpty() ? internal(error.message) : Response::Error(error.status, error.code, error.message);
    }

    Response ofStart(Engine::StartOutcome outcome, const QString &engineText) {
        const auto *found = std::find_if(std::begin(startErrors), std::end(startErrors),
                                         [outcome](const auto &error) { return error.outcome == outcome; });
        const auto &error = found == std::end(startErrors) ? startErrors[0] : *found;
        return Response::Error(error.status, QLatin1String(error.code), engineText.isEmpty() ? QString(QLatin1String(error.text)) : engineText);
    }
}
