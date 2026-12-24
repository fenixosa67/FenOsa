// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/subscription/Download.h"

// The routing rules that a provider sends with its servers.
namespace Subscription {
    // What came with a document: a link from the header or the text, or the rules of the configurations in it.
    // "off" when the provider says that it has none; empty when it says nothing.
    QString RoutingOf(const Download &download);

    // Some providers send rules only to the program Happ, so this asks as if it were that one. Everything else in the answer
    // is left alone.
    QString AskForRouting(const QString &url, RequestIdentity identity);
}
