// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/sys/CoreElevation.hpp"

#include <QString>

// The grant as it lies on the computer: a folder under Program Files with a copy of the core and a record of what was copied, and the
// scheduled task that starts this copy. Only administrators can write there; the core next to FenOsa may lie in a folder that
// everybody can write to, so it must never be started with their rights itself.
namespace Sys::CoreGrant {
    // Everything that belongs to one copy of FenOsa and one user.
    struct Place {
        QString gui;
        QString core;
        QString sid;
        QString task;
        QString folder; // empty if Windows does not name its Program Files or the user
    };
    Place placeFor(const QString &gui, const QString &core, const QString &sid);

    CoreElevation::Status look(const Place &place);
    bool leavesNoTrace(const Place &place);
    // Whether the protected copy is new enough to replace itself, and the core next to FenOsa comes with the list that it wants to see.
    bool canRenew(const Place &place);

    // Both need administrator rights. With a crash folder, Windows is asked to save memory dumps there.
    CoreElevation::HelperExit give(const Place &place, const QString &crashFolder);
    CoreElevation::HelperExit take(const Place &place);
}
