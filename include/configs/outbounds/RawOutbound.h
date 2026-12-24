// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QJsonValue>

#include "include/configs/parts/Security.h"

// Outbounds and configurations that the user keeps as JSON: what can be told about the server from it.
namespace Configs {
    // The outbound that a configuration sends traffic to unless its rules say otherwise. Empty when that leads to no server.
    QJsonObject SingBoxEgress(const QJsonObject &config);
    QJsonObject XrayEgress(const QJsonObject &config);

    // Unknown and empty for an outbound without a server.
    SecurityInfo SingBoxSecurity(const QJsonObject &outbound);
    SecurityInfo XraySecurity(const QJsonObject &outbound);
    QJsonObject SingBoxIdentity(const QJsonObject &outbound);
    QJsonObject XrayIdentity(const QJsonObject &outbound);

    // As they are written, undefined when there is none.
    struct XrayAddress {
        QJsonValue host = QJsonValue::Undefined, port = QJsonValue::Undefined;
    };
    XrayAddress XrayServerAddress(const QJsonObject &outbound);
} // namespace Configs
