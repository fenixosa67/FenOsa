// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

#include <memory>

#include "include/database/entities/EndpointSource.h"
#include "include/database/entities/Profile.h"

// A server can be reached at another address than its own, for example the best one of an IP list.
namespace Configs {
    // The address to use instead; empty when the server keeps its own.
    struct EndpointResolution {
        QString address;
        int port = 0;    // 0 keeps the server's port
        QString origin;  // where the address comes from, for hints and the log
        QString problem; // why the source has no address
    };

    EndpointResolution ResolveEndpointSource(const EndpointSource &source);

    // The same server at another address: the name it proves itself with stays the old one. Null when
    // the profile has no single server to move.
    std::shared_ptr<Profile> CloneProfileWithServer(const std::shared_ptr<Profile> &base, const QString &address, int port);

    // The address to show for a profile: the one it is really reached at. An IP list is read once.
    QString DisplayEffectiveAddress(const std::shared_ptr<Profile> &profile);
} // namespace Configs
