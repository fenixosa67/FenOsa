// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

// Whom this process runs as.
namespace Sys::Account {
    // "S-1-5-21-…"; the same with and without administrator rights. Empty when Windows does not say.
    const QString &sid();

    // "COMPUTER\name", the way Task Scheduler writes the author of a task.
    QString name();

    // This very process has administrator rights.
    bool elevated();

    // The user is an administrator, and this process got only the rights of a standard user.
    bool canBeElevated();
}
