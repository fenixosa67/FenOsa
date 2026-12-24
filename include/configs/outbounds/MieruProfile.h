// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <optional>

#include "include/configs/outbounds/mieru.h"

namespace Configs {
    // What "mieru export config" writes: the client's whole configuration as protobuf, of which one profile is used.
    struct MieruProfile {
        QString name;
        QString username, password;
        bool isPasswordHashed = false;
        QString server;
        QList<MieruPort> ports;
        // By their names, or as a number when it is not known.
        QString mtu, multiplexing, handshake;
        QByteArray trafficPattern;

        // How much of the configuration there is no place for.
        int otherProfiles = 0, otherServers = 0;
        bool hasDialer = false;

        static std::optional<MieruProfile> Read(const QByteArray &configuration);
    };

    extern const QStringList mieruMultiplexingNames;
    extern const QStringList mieruHandshakeNames;
}
