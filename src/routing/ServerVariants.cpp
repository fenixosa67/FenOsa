// FenOsa · 2026-12-23 · GPL-3.0
#include "include/routing/ServerVariants.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace Routing {
    namespace {
        constexpr QLatin1String variantsMark("fenosa-scoped:");
        constexpr QLatin1String variantsServers("names"); // of pairs: the name of a server, the number of its variant
        constexpr QLatin1String variantsRules("variants");
    }

    QString ServerVariants::toText() const {
        QJsonArray names, rules;
        for (const auto &server : servers) names.append(QJsonArray{server.name, server.variant});
        for (const auto &variant : variants) rules.append(variant);
        const QJsonObject json{{variantsServers, names}, {variantsRules, rules}};
        return variantsMark + QString::fromUtf8(QJsonDocument(json).toJson(QJsonDocument::Compact));
    }

    std::optional<ServerVariants> ServerVariants::fromText(const QString &text) {
        if (!text.startsWith(variantsMark)) return std::nullopt;
        const auto json = QJsonDocument::fromJson(text.sliced(variantsMark.size()).toUtf8()).object();
        ServerVariants result;
        for (const auto &item : json[variantsServers].toArray())
            if (const auto pair = item.toArray(); pair.size() == 2) result.servers << Server{pair[0].toString(), pair[1].toInt(-1)};
        for (const auto &variant : json[variantsRules].toArray()) result.variants << variant.toObject();
        return result;
    }
}
