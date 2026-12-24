// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

namespace Configs {
    class Server;

    // A new server of this type, never null. When the type is not known, it can only be shown and
    // deleted.
    Server *NewOutboundByType(const QString &type);

    // Why a server of this type is not taken from links, subscriptions and shared routes; empty when
    // it is.
    QString RefusedForeignType(const QString &type);
} // namespace Configs
