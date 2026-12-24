// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/RouteProfile.h"

#include <QString>

#include <memory>

namespace Routing {
    // The routing profile that a subscription provides: a link of Happ ("happ://routing/add/<base64>"), its JSON alone, or a link of
    // this program (fenosa://route/…). A provider only gets to say what goes through the proxy, directly or nowhere: DNS settings,
    // endpoints and rules that name a server of this computer are left out.
    // Null without an error when nothing is provided ("off"). The last three may be null.
    std::shared_ptr<Configs::RouteProfile> ReadProvidedRoute(const QString &value, int *imported, int *dropped, QString *error);
}
