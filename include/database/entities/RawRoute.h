// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

#include <functional>
#include <map>

// The `route` section of sing-box that a raw routing profile holds as text. Where the core wants the tag of an outbound, this has its number:
// a server profile or one of outboundID.
namespace Configs {
    // Replaces every one of them, however deep it is.
    QJsonObject ReplaceRawOutbounds(const QJsonObject &route, const std::function<QJsonValue(int id)> &replacement);

    QList<int> RawOutbounds(const QJsonObject &route); // each once, in the order they are met

    // Those that have no tag go through the proxy.
    QJsonObject RawOutboundsToTags(const QJsonObject &route, const std::map<int, QString> &tags);
}
