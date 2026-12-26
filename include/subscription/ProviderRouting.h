// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/subscription/Download.h"

// The routing rules that a provider sends with its servers.
namespace Subscription {
    // What came with a document: a link from the header or the text, or the rules of the configurations in it.
    // "off" when the provider says that it has none; empty when it says nothing.
    QString RoutingOf(const Download &download);

    // The alternate document may also contain complete Xray balancers for placeholder links.
    // Asks over HTTPS only; with allowLocal also a provider on this computer.
    QString AskForRouting(const QString &url, RequestIdentity identity, QByteArray *alternate = nullptr, bool allowLocal = false);
}
