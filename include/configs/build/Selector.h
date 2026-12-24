// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QString>

#include "include/configs/build/Draft.h"

namespace Configs::Building {
    struct SelectorRequest {
        QString tag;
        QString through; // what every server of the selector is reached through; empty when directly
        bool isThroughAskingDns = false;
        // Off when more hops come after the selector: a connection names the last of them, so nobody
        // can tell which server it used.
        bool isCountingServers = true;
        QList<ProfilePtr> alsoCredited; // profiles that the traffic of every server counts for
        int wrappedGroupId = -1; // servers of this group do not add its proxies, the selector has them
    };

    struct SelectorOutput {
        QString error;
        bool isAskingDns = false; // some server looks names up with the DNS rules
    };

    // Adds a selector and a chain for each of its servers to the draft. The core refuses the whole
    // configuration for one bad server, so those are left out.
    SelectorOutput BuildSelector(Draft &draft, const ProfilePtr &selector, const SelectorRequest &request);
} // namespace Configs::Building
