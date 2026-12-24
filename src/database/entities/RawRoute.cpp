// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/RawRoute.h"

#include <QJsonArray>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        using Replacement = std::function<QJsonValue(int)>;

        QJsonValue replaced(const QJsonValue &value, const Replacement &replacement) {
            if (value.isArray()) {
                QJsonArray items;
                for (const auto &item : value.toArray()) items << replaced(item, replacement);
                return items;
            }
            return value.isObject() ? QJsonValue(ReplaceRawOutbounds(value.toObject(), replacement)) : value;
        }
    }

    QJsonObject ReplaceRawOutbounds(const QJsonObject &route, const Replacement &replacement) {
        auto result = route;
        for (auto it = result.begin(); it != result.end(); ++it) {
            const QJsonValue value = it.value();
            const bool outbound = (it.key() == "outbound"_L1 || it.key() == "final"_L1) && value.isDouble();
            it.value() = outbound ? replacement(value.toInt()) : replaced(value, replacement);
        }
        return result;
    }

    QList<int> RawOutbounds(const QJsonObject &route) {
        QList<int> found;
        ReplaceRawOutbounds(route, [&found](int id) {
            if (!found.contains(id)) found << id;
            return QJsonValue(id);
        });
        return found;
    }

    QJsonObject RawOutboundsToTags(const QJsonObject &route, const std::map<int, QString> &tags) {
        return ReplaceRawOutbounds(route, [&tags](int id) {
            const auto tag = tags.find(id);
            return tag == tags.end() ? QJsonValue("proxy"_L1) : QJsonValue(tag->second);
        });
    }
}
