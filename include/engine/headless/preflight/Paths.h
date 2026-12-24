// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

namespace Headless::Preflight {
    // As this system writes it.
    QString shown(const QString &path);
    // The same, ready to be pasted into a shell.
    QString forCommand(const QString &path);

    // This user may write to it; for a folder: may create files in it.
    bool mayWrite(const QString &path);
    // The folder that is there already and in which a missing path would have to be created. Empty: there is none.
    QString nearestExisting(const QString &path);
    // The folder does not have to exist: this user may create it, then.
    bool mayCreateIn(const QString &folder);
} // namespace Headless::Preflight
