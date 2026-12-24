// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/vpn/VpnAuth.h"

namespace Engine {
    struct VpnReport {
        bool isAnswered = false;
        QList<VpnEndpointState> endpoints;
        QList<VpnAuthChallenge> challenges;
    };

    // Asks the core about all the endpoints that run now. Waits for the answer, so not for the main thread.
    VpnReport AskForVpnReport();
}
