// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/RouteRule.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

#include <memory>
#include <optional>

// Rules that come from outside: a shared profile, a remote one, a pasted list.
namespace Configs {
    // `position` counts from 1. A rule is dropped when something in it is not understood and it could then take more traffic than it
    // should; other mistakes are repaired. The notes tell about both. The outbound of an endpoint rule stays the number it is.
    std::shared_ptr<RouteRule> RuleFromJson(const QJsonObject &json, int position, QStringList &notes);

    // The old kind of a shared profile: only the rules. Nothing but the error if the list cannot be used.
    std::optional<QList<std::shared_ptr<RouteRule>>> RulesFromJson(const QJsonArray &array, QStringList &notes, QString &error);
}
