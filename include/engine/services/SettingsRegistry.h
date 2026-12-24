// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/services/ServiceTypes.h"

#include <QJsonObject>
#include <QStringList>

#include <optional>

namespace Configs {
    struct SettingsValues;
}

// The settings as the control API has them, and rules for settings that go beyond a single one.
namespace Engine::SettingsRegistry {
    QJsonObject Values();

    struct Context {
        bool systemProxyOn = false;
    };
    struct PutResult {
        QStringList changed; // names of the API, sorted
    };
    // Takes over all of the values or, if there is something wrong with one of them, none. Main thread.
    std::optional<ServiceError> Put(const QJsonObject &patch, const Context &context, PutResult *result);

    // Whether `next` puts something on a port that something else uses. Ports that clashed before and stay are let alone.
    // The answer is in the words of the API ("bad_request") or with the names in the database ("port_conflict").
    std::optional<ServiceError> PortConflict(const Configs::SettingsValues &current, const Configs::SettingsValues &next, bool apiNames);

    // The settings, by their names in the database, that belong to this computer: a restored backup leaves them alone.
    const QStringList &HostKeys();
}
