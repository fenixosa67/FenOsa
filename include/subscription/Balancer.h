#pragma once

#include <algorithm>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

namespace Subscription {
    // Before the first probe finishes, Xray uses fallbackTag. Some feeds name
    // a missing exit. Stay inside the selected VLESS pool, never use direct.
    inline void RepairMissingFallback(QJsonObject &config) {
        const auto exits = config["outbounds"].toArray();
        QSet<QString> tags;
        for (const auto &exit : exits) tags.insert(exit.toObject()["tag"].toString());
        auto routing = config["routing"].toObject();
        auto pools = routing["balancers"].toArray();
        for (qsizetype i = 0; i < pools.size(); ++i) {
            auto pool = pools.at(i).toObject();
            const auto fallback = pool["fallbackTag"].toString();
            if (fallback.isEmpty() || tags.contains(fallback) ||
                pool["strategy"].toObject()["type"].toString() != QLatin1String("leastPing")) continue;
            const auto prefixes = pool["selector"].toArray();
            for (const auto &exit : exits) {
                const auto obj = exit.toObject();
                const auto tag = obj["tag"].toString();
                if (obj["protocol"].toString() != QLatin1String("vless") || tag.isEmpty()) continue;
                if (!std::any_of(prefixes.begin(), prefixes.end(), [&](const QJsonValue &prefix) {
                    return !prefix.toString().isEmpty() && tag.startsWith(prefix.toString());
                })) continue;
                pool["fallbackTag"] = tag;
                pools[i] = pool;
                routing["balancers"] = pools;
                config["routing"] = routing;
                break;
            }
        }
    }
}
