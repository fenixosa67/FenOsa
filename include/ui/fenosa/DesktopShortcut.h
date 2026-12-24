// FenOsa · 2026-12-24 · GPL-3.0
#pragma once

#include <QString>

// The shortcut to this Feno on the desktop of Windows. Feno.exe works only next to its libraries, so it is the shortcut that belongs
// on the desktop, not the program.
namespace Fenosa::DesktopShortcut {
    // Not on other systems, and not for a copy that was started for a trial with a data folder of its own.
    bool isPossible();
    bool exists();

    // Both return what went wrong, empty when all is well.
    QString create();
    QString remove();

    // The folder of the program has been moved: its shortcuts lead there again.
    void repair();

    // The program was opened inside an archive. Its files will be gone soon.
    bool isInArchive();
}
