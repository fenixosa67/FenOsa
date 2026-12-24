// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/AutoRun.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QStandardPaths>

#include "include/sys/linux/DesktopEntry.h"

namespace {
    QString autostartEntry() {
        return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QStringLiteral("/autostart/")
            + QCoreApplication::applicationName() + QStringLiteral(".desktop");
    }

    QStringList autostartLines() {
        QString program = Sys::DesktopEntry::program();
#ifndef FENOSA_DESKTOP_EXEC // that one is a command of the package, ready to use
        // The desktop splits the line at spaces.
        const QString quoted = Sys::DesktopEntry::quoted(program);
        const bool hasSpecialCharacters = quoted.size() != program.size() + 2;
        if (hasSpecialCharacters || program.contains(u' ')) program = quoted;
#endif
        return {QStringLiteral("[Desktop Entry]"),
                QStringLiteral("Name=") + QCoreApplication::applicationName(),
                // -appdata has no meaning any more, but an older version that is put back over this one needs it.
                QStringLiteral("Exec=%1 -tray -appdata").arg(program),
                QStringLiteral("Terminal=false"),
                QStringLiteral("Categories=Network"),
                QStringLiteral("Type=Application"),
                QStringLiteral("StartupNotify=false"),
                QStringLiteral("X-GNOME-Autostart-enabled=true")};
    }

    QString removeAutostart() {
        QFile file(autostartEntry());
        return !file.exists() || file.remove() ? QString() : file.errorString();
    }
}

bool AutoRun_IsEnabled() { return QFile::exists(autostartEntry()); }

bool AutoRun_SetEnabled(bool enable, QString *error) {
    const QString problem = enable ? Sys::DesktopEntry::write(autostartEntry(), autostartLines()) : removeAutostart();
    if (error != nullptr && !problem.isEmpty()) *error = problem;
    return problem.isEmpty();
}

void AutoRun_FixTaskIfNeeded() {}

void AutoRun_MigrateIfNeeded() {}
