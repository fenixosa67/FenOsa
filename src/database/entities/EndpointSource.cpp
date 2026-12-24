// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/EndpointSource.h"

namespace Configs {
    QJsonObject EndpointSource::ToJson() const {
        QJsonObject json;
        if (mode == Mode::Own) json["mode"] = "own";
        if (mode == Mode::IpList) json = {{"mode", "list"}, {"list", ipListId}};
        return json;
    }

    EndpointSource EndpointSource::FromJson(const QJsonObject &json) {
        const auto mode = json["mode"].toString();
        if (mode == QLatin1String("own")) return {Mode::Own};
        const int list = json["list"].toInt(-1);
        if (mode == QLatin1String("list") && list >= 0) return {Mode::IpList, list};
        return {};
    }
}
