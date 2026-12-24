// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

namespace Routing {
    // Gives a group the routing that its subscription provides, in any form that ReadProvidedRoute or EmbeddedRouting knows. It becomes
    // a routing profile that belongs to the group: made by the first import, updated by the later ones, with the user's own rules and
    // default kept. Reads the text at once and does the rest on the main thread. Nothing happens for "off" or an empty text.
    void ImportForGroup(int gid, const QString &value);
}
