// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/services/ServiceTypes.h"

#include <QJsonObject>
#include <QList>
#include <QStringList>

#include <memory>
#include <optional>

namespace Configs {
    class RouteProfile;
}

// Every change of the saved routing profiles, by a window or by the control API, goes through here. It is announced with
// EngineEvents::RoutesChanged and, if it concerns the active profile, asks for a restart. Main thread only.
namespace Engine::RouteService {
    // --- For the control API

    // What a client needs to build an editor of rules.
    QJsonObject SchemaJson();
    // All of the profile that can be edited.
    QJsonObject DetailJson(const Configs::RouteProfile &route);

    // `warnings` gets what is odd about the profile and was put up with or put right.
    std::optional<ServiceError> Create(const QJsonObject &body, int *routeId, QStringList *warnings);
    std::optional<ServiceError> Update(int routeId, const QJsonObject &body, QStringList *warnings);
    // Not the last one.
    std::optional<ServiceError> Delete(int routeId);

    // --- For profiles that are ready

    std::optional<ServiceError> Add(const std::shared_ptr<Configs::RouteProfile> &route);
    // An edited copy takes the place of the profile. The caller has seen to it that nobody else is editing.
    std::optional<ServiceError> Save(const std::shared_ptr<Configs::RouteProfile> &route);
}
