// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Server.hpp"

#include <QHostAddress>
#include <QString>

namespace Headless {
    // Where an API listener listens.
    struct ApiPort {
        QHostAddress address;
        quint16 port = 0;

        static ApiPort of(const RemoteApi::Config &config);

        // "127.0.0.1:19095", "[::1]:19095", "*:19095". RemoteApi::ParseListen reads it.
        [[nodiscard]] QString text() const;
        // Where a client on this computer reaches it.
        [[nodiscard]] ApiPort fromHere() const;

        // Another FenOsa listens there. Asks it, which can take two seconds.
        [[nodiscard]] bool isHeldByFenOsa() const;
        [[nodiscard]] bool isFree() const;

        // A single address that can disappear, together with the network it belongs to.
        [[nodiscard]] bool canDisappear() const;
        [[nodiscard]] bool isPresent() const;
    };
} // namespace Headless
