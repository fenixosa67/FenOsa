// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

namespace Sys::Hardening {
    // First thing in main(): DLLs load only from the program's folder and System32, never from the current folder, and never
    // files that a low-integrity program (a sandboxed browser tab, say) has written.
    void restrictDllSearch();

    // Closes the folder with subscriptions, keys and logs to the other accounts of this computer: only this user, SYSTEM and
    // administrators keep access. Only on the system drive: a portable copy on another disk may move to another computer, where
    // this user does not exist. Returns an error text or nothing.
    QString closeToOtherUsers(const QString &folder);
}
