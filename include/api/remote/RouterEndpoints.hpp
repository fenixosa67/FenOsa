// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Message.hpp"

#include <QStringView>

#include <optional>
#include <span>

// Every endpoint of the API: what it is called, who may use it, and the function that answers.
namespace RemoteApi {
    struct Desk;

    struct Call {
        const Request &request; // only until the handler returns
        Responder respond;
        int id = -1; // the number in the path
    };

    // Returns the answer, or nothing when it is given later through `call.respond`.
    using Handler = std::optional<Response> (*)(Desk &desk, const Call &call);

    enum class Access { Everyone, Admin }; // Admin: from this device only, unless the user allows more

    struct Endpoint {
        QLatin1String method;
        QLatin1String path; // "{id}" stands for a number
        Access access;
        Handler handler;
    };

    std::span<const Endpoint> Endpoints();

    // Whether `path` is one of `pattern`. Sets the id when the pattern has one.
    bool MatchPath(QStringView pattern, QStringView path, int &id);
}

namespace RemoteApi::Handlers {
    // ---- What there is ----
    std::optional<Response> getStatus(Desk &desk, const Call &call);
    std::optional<Response> getGroups(Desk &desk, const Call &call);
    std::optional<Response> getProfiles(Desk &desk, const Call &call);
    std::optional<Response> getProfile(Desk &desk, const Call &call);
    std::optional<Response> getLiveStats(Desk &desk, const Call &call);
    std::optional<Response> getTrafficStats(Desk &desk, const Call &call);
    std::optional<Response> getLogs(Desk &desk, const Call &call);
    std::optional<Response> getEvents(Desk &desk, const Call &call);

    // ---- Connecting ----
    std::optional<Response> putConnection(Desk &desk, const Call &call);
    std::optional<Response> deleteConnection(Desk &desk, const Call &call);
    std::optional<Response> putModes(Desk &desk, const Call &call);
    std::optional<Response> getConnections(Desk &desk, const Call &call);
    std::optional<Response> deleteConnections(Desk &desk, const Call &call);

    // ---- Tests ----
    std::optional<Response> postTest(Desk &desk, const Call &call);
    std::optional<Response> getTests(Desk &desk, const Call &call);
    std::optional<Response> getTest(Desk &desk, const Call &call);
    std::optional<Response> deleteTest(Desk &desk, const Call &call);
    std::optional<Response> deleteResults(Desk &desk, const Call &call);

    // ---- Groups and profiles ----
    std::optional<Response> postImport(Desk &desk, const Call &call);
    std::optional<Response> postGroup(Desk &desk, const Call &call);
    std::optional<Response> postGroupUpdate(Desk &desk, const Call &call);
    std::optional<Response> postGroupsUpdate(Desk &desk, const Call &call);
    std::optional<Response> deleteGroup(Desk &desk, const Call &call);
    std::optional<Response> deleteProfiles(Desk &desk, const Call &call);
    std::optional<Response> getProfileConfig(Desk &desk, const Call &call);
    std::optional<Response> putProfileConfig(Desk &desk, const Call &call);

    // ---- Routing profiles ----
    std::optional<Response> getRoutes(Desk &desk, const Call &call);
    std::optional<Response> putActiveRoute(Desk &desk, const Call &call);
    std::optional<Response> getRouteSchema(Desk &desk, const Call &call);
    std::optional<Response> getRoute(Desk &desk, const Call &call);
    std::optional<Response> postRoute(Desk &desk, const Call &call);
    std::optional<Response> putRoute(Desk &desk, const Call &call);
    std::optional<Response> deleteRoute(Desk &desk, const Call &call);

    // ---- The program itself ----
    std::optional<Response> getSettings(Desk &desk, const Call &call);
    std::optional<Response> putSettings(Desk &desk, const Call &call);
    std::optional<Response> postRuleSetsUpdate(Desk &desk, const Call &call);
    std::optional<Response> getGeoAssets(Desk &desk, const Call &call);
    std::optional<Response> postGeoAssetsUpdate(Desk &desk, const Call &call);
    std::optional<Response> getWarp(Desk &desk, const Call &call);
    std::optional<Response> putWarp(Desk &desk, const Call &call);
    std::optional<Response> postWarpRegister(Desk &desk, const Call &call);
    std::optional<Response> postRestart(Desk &desk, const Call &call);
    std::optional<Response> postShutdown(Desk &desk, const Call &call);

    // ---- Backups ----
    std::optional<Response> postBackup(Desk &desk, const Call &call);
    std::optional<Response> getBackup(Desk &desk, const Call &call);
    std::optional<Response> deleteBackup(Desk &desk, const Call &call);
    std::optional<Response> postRestore(Desk &desk, const Call &call);
    std::optional<Response> putRestoreChunk(Desk &desk, const Call &call);
    std::optional<Response> getRestore(Desk &desk, const Call &call);
    std::optional<Response> deleteRestore(Desk &desk, const Call &call);
    std::optional<Response> postRestoreApply(Desk &desk, const Call &call);
}
