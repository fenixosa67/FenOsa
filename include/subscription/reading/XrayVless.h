// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/validation/Validation.h"

#include <QJsonObject>
#include <QList>
#include <QString>

namespace Configs {
    class xrayVless;
}

// An Xray outbound of the protocol VLESS as a server that can be edited, and what would be lost on the way.
namespace Subscription::Reading {
    // The server and the user out of "vnext" into the settings themselves, as the server type reads them.
    // Empty if this is no VLESS or it names no server.
    QJsonObject FlatVless(const QJsonObject &outbound, Validation::Issues &issues);

    // A setting for the protection of the connection that Xray would read but the server type does not.
    struct LostKey {
        // Where it stands, dot by dot.
        QString path;
        // The one spelling that would have been read; empty if there is no place for this setting.
        QString spelling;
        // Without it the connection is less safe.
        bool isProtection = false;
    };

    QList<LostKey> LostKeysOf(const QJsonObject &outbound);
    Validation::Issue AboutLostKey(const LostKey &key);

    // Whether reading silently put something right. Xray would refuse such an outbound as it was written.
    bool WasRepaired(const QJsonObject &outbound, const Configs::xrayVless &server);
}
