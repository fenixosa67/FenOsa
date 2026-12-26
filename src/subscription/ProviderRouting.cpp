// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/ProviderRouting.h"

#include "include/base/UserLog.h"
#include "include/routing/EmbeddedRouting.h"
#include "include/subscription/DocumentReader.h"

#include <QHostAddress>
#include <QUrl>

namespace Subscription {
    QString RoutingOf(const Download &download) {
        const bool off = download.routing.compare(QLatin1String("off"), Qt::CaseInsensitive) == 0;
        if (!download.routing.isEmpty() && !off) return download.routing;
        if (const auto link = RoutingLinkIn(download.body); !link.isEmpty()) return link;
        return off ? download.routing : Routing::EmbeddedRouting(download.body);
    }

    QString AskForRouting(const QString &url, RequestIdentity identity, QByteArray *alternate, bool allowLocal) {
        const QUrl address(url);
        if (address.scheme() != QLatin1String("https") && !(allowLocal && QHostAddress(address.host()).isLoopback())) return {};
        identity.userAgent = QStringLiteral("Happ/2.0");
        const auto download = Fetch(url, {}, identity);
        if (const auto &device = download.device; device.refused()) {
            LogForUser(QStringLiteral("[Routes] provider refused: required %1, limit %2, blocked %3").arg(device.required()).arg(device.limitReached).arg(device.blocked));
            return {};
        }
        if (alternate && download.ok()) *alternate = download.body;
        return download.ok() ? RoutingOf(download) : QString();
    }
}
