// FenOsa · 2026-12-24 · GPL-3.0
#pragma once

#include <QString>

#include <optional>

// Shortcuts of Windows, the .lnk files.
namespace Sys::Shortcut {
    // The program that a shortcut starts. Nothing if the file cannot be read or leads elsewhere, to a page for instance.
    std::optional<QString> TargetOf(const QString &file);

    // Writes the file, also over an older one. Returns what Windows says against it, empty when it is done.
    QString Write(const QString &file, const QString &program, const QString &description);
}
