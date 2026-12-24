// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QString>

// Every Tailscale profile is a machine of its own in the user's network. The core keeps what makes it that machine, its keys
// too, in a folder per profile.
namespace Configs {
    // Relative to the core's working directory, the program's data folder. The core accepts no other place.
    QString TailscaleStateFolder(int profileId);

    // For deleted profiles, of whatever type. A folder that the running core still uses stays until the next start.
    void RemoveTailscaleState(const QList<int> &profileIds);

    // At startup, before any core runs. Removes what deleted profiles left behind. The one machine that all profiles were
    // before they got folders goes to the oldest of them, once.
    void TidyTailscaleState();
}
