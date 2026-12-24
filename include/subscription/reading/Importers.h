// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/subscription/reading/Collector.h"
#include "include/subscription/reading/Formats.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <string_view>

// The readers of the single formats. Each passes what it finds to the collector, in the order of the document.
namespace Subscription::Reading {
    // One of the four formats of Xray.
    void ImportXray(const QJsonDocument &json, JsonFormat format, Collector &collector);

    // A whole config or a bare list of outbounds.
    void ImportSingBox(const QJsonDocument &json, Collector &collector);

    // A single outbound stays as it was written; the text is the same as the object, without comments.
    void ImportSingBoxOutbound(const QJsonObject &outbound, std::string_view text, Collector &collector);

    void ImportSip008(const QJsonArray &servers, Collector &collector);
    void ImportTrustTunnel(const QJsonObject &answer, Collector &collector);

    // YAML, or JSON of the same shape.
    void ImportClash(std::string_view text, Collector &collector);

    // The name goes before those found inside.
    void ImportWireGuard(std::string_view text, const QString &name, Collector &collector);

    // The name is used if the file has none of its own.
    void ImportOpenVpn(std::string_view text, const QString &name, Collector &collector);
    void ImportOpenConnect(std::string_view text, const QString &name, Collector &collector);
    void ImportAnyConnectXml(std::string_view text, Collector &collector);

    // One link that is not an export with whole configs inside. The name is for WireGuard links that have none.
    void ImportLink(std::string_view line, const QString &name, Collector &collector);
}
