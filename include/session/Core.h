// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/RPC.h"

#include <QString>

#include <optional>

// The core's program file and its rights. Tun Mode and the kill switch need a core with administrator rights.
namespace Core {
    QString ProgramPath();
#ifdef Q_OS_UNIX
    // Whether the file of the core itself has the rights: it belongs to root and runs as root whoever starts it.
    bool HasRightsOfItsOwn();
#endif

    // The rest is for the main thread. Before the core has told its rights, nothing is known.
    std::optional<API::PrivilegeInfo> Rights();
    void SetRights(const API::PrivilegeInfo &rights);

    // As administrator (Windows), as root, or with what Tun needs (Linux). On Windows the core of a program that is run as
    // administrator has the same rights, so that is known at once.
    std::optional<bool> IsPrivileged();
    // Waits for the core's answer when it is not known yet; false when the core does not answer.
    bool AskIsPrivileged();

    // Where the core could not open the Tun device, asks again: the device can appear while the core runs.
    void RecheckTunDevice(int timeoutMs);
}
