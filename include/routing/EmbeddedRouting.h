// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QString>

namespace Routing {
    // The routing in the Xray configs that a subscription consists of, as a text for ImportForGroup. Empty when there is none, or when
    // lists for "direct", "proxy" and "block" cannot say the same.
    QString EmbeddedRouting(const QByteArray &body);
}
