// FenOsa · 2026-12-25 · GPL-3.0
#pragma once

#include <QtGlobal>

namespace Fenosa {
#ifdef Q_OS_WIN
    // For "--elevated-helper uninstall", which the uninstaller of Windows calls before it deletes the files, and for no other order:
    // takes back what would outlive them and needs no administrator. The program is not running any more.
    void takeBackBeforeRemoval(int argc, char *argv[]);
#endif
} // namespace Fenosa
