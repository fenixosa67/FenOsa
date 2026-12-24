// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <QStringList>

// The .desktop files with which FenOsa makes itself known to the desktop.
namespace Sys::DesktopEntry {
    // What starts this FenOsa again. Not the running file for an AppImage: that one is gone after the exit.
    QString program();

    // The program as the Exec line wants it, in double quotes.
    QString quoted(const QString &program);

    // Writes the file and the folders above it. Returns what went wrong.
    QString write(const QString &path, const QStringList &lines);

    QStringList read(const QString &path); // the lines, without spaces around them
}
