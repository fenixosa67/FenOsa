// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/RouteProfile.h"

#include <QString>

#include <memory>

// Routing profiles that have a web address, where others keep the rules.
namespace Routing {
    // Loads the rules anew into this object and saves nothing. Blocks on the network, so never on the main thread.
    // Returns the error, or nothing; `warnings` get what was left out, a line each.
    QString UpdateFromWeb(const std::shared_ptr<Configs::RouteProfile> &profile, QString *warnings = nullptr);

    // Updates and saves all of them in the background, or only those that may update by themselves. Main thread. The log tells how
    // it went; a running connection is not restarted, the window only offers it.
    void UpdateAllFromWeb(bool onlyAutomatic = false);
}
