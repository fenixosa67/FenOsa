// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/services/ServiceTypes.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

namespace Configs {
    class RouteProfile;
}

namespace Engine {
    class FieldReader;

    // A routing profile while a request of the control API is worked into it. It is not saved here: the caller does that with
    // route() if finish() has nothing against it.
    class RouteDraft {
    public:
        explicit RouteDraft(std::shared_ptr<Configs::RouteProfile> route);

        // Takes over every field of the request. Refuses only a request that is malformed; what is wrong with the profile itself is
        // for finish().
        std::optional<ServiceError> apply(const QJsonObject &body);
        std::optional<ServiceError> finish();

        [[nodiscard]] const std::shared_ptr<Configs::RouteProfile> &route() const { return m_route; }
        [[nodiscard]] const QStringList &warnings() const { return m_warnings; }

    private:
        // Each returns why the request cannot be meant so, or nothing.
        QString takeRules(const QJsonValue &rules);
        QString takeSimpleLists(const QJsonValue &lists);
        QString takeDns(const QJsonValue &settings);

        void takeEndpoints(const std::optional<QList<int>> &endpoints, const std::optional<QList<int>> &withInnerHops);
        void nameRules();
        void checkRules();

        std::shared_ptr<Configs::RouteProfile> m_route;
        QStringList m_problems;
        QStringList m_warnings;
    };
}
