// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QStringList>
#include <QUrlQuery>

#include <optional>

#include "include/validation/Validation.h"

// What Cloudflare's WARP and other MASQUE servers have in common.
namespace Configs {
    class TLS;

    // Every device of WARP has it.
    inline constexpr QLatin1StringView warpDeviceAddress("172.16.0.2/32");

    // Addresses inside the tunnel. The core wants a prefix, so a bare one gets /32 or /128. Import leaves out what is none.
    QStringList MasqueAddresses(const QStringList &items);
    // TLS as the core takes it here, where it is always on and never REALITY.
    QJsonObject MasqueTls(const TLS &tls);

    // The headers of the request in a link, which some programs encode twice. Nothing: they are no JSON object.
    std::optional<QJsonObject> MasqueLinkHeaders(const QUrlQuery &query);
    bool IsAuthorizationHeader(const QString &name);

    namespace Checks {
        // Base64 of DER, with the "=" at the end.
        QString MasqueKey(const QString &key, Validation::Empty empty);
    }
} // namespace Configs
