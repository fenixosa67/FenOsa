// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

// Whether FenOsa starts by itself when the user signs in: a scheduled task on Windows, an entry of the autostart folder on Linux,
// a login item on macOS.

bool AutoRun_IsEnabled();

// False if the system refused; error then holds its words.
bool AutoRun_SetEnabled(bool enable, QString *error = nullptr);

// Windows only, nothing elsewhere: brings the task of an earlier version, or of other rights than now, up to date.
void AutoRun_FixTaskIfNeeded();

// Windows only, nothing elsewhere: turns the entry of the Run key, which old versions wrote, into the task.
void AutoRun_MigrateIfNeeded();

#ifdef Q_OS_WIN
// For the helper that gives the core its rights: from now on the task of that program, if there is one, starts it without them.
void AutoRun_SetLeastPrivilege(const QString &exePath);
#endif
