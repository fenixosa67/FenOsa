// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

namespace Sys {
    // The name of the program a process runs, without its folder; on Linux only the first 15 characters. Empty: no such process,
    // or nothing is known about it.
    QString ProcessName(qint64 pid);
}
