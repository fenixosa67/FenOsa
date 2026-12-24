// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/UrlScheme.hpp"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>

#include "include/sys/linux/DesktopEntry.h"

// One hidden entry in the user's folder of applications stands for both associations; its MimeType line says which are on.

namespace {
    const QStringList &handledTypes(Association what) {
        static const QStringList links{QStringLiteral("x-scheme-handler/fenosa")};
        static const QStringList files{QStringLiteral("application/json"), QStringLiteral("application/yaml"), QStringLiteral("text/yaml")};
        return what == Association::Links ? links : files;
    }

    QString applicationsFolder() { return QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation); }

    QString handlerEntry() { return applicationsFolder() + QStringLiteral("/fenosa-url-handler.desktop"); }

    QString handlerExec() { return QStringLiteral("Exec=%1 %U").arg(Sys::DesktopEntry::quoted(Sys::DesktopEntry::program())); }

    // The types the entry has now. Those that FenOsa does not handle any more are left out.
    QStringList registeredTypes() {
        const auto mark = QStringLiteral("MimeType=");
        QStringList found;
        for (const auto &line : Sys::DesktopEntry::read(handlerEntry())) {
            if (!line.startsWith(mark)) continue;
            for (const auto &type : line.sliced(mark.size()).split(u';', Qt::SkipEmptyParts)) {
                if (handledTypes(Association::Links).contains(type) || handledTypes(Association::ConfigFiles).contains(type)) found << type;
            }
        }
        return found;
    }

    // No icon theme knows FenOsa when it runs from a folder or an AppImage, so the picture is put next to its data.
    QString unpackedIcon() {
        const QDir folder(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
        const QString path = folder.filePath(QStringLiteral("fenosa.png"));
        folder.mkpath(QStringLiteral("."));
        QFile::remove(path);
        return QFile::copy(QStringLiteral(":/FenOsa/FenOsa.png"), path) ? path : QStringLiteral("fenosa");
    }

    QStringList handlerLines(const QStringList &types, const QString &icon) {
        return {QStringLiteral("[Desktop Entry]"),
                QStringLiteral("Type=Application"),
                QStringLiteral("Name=FenOsa"),
                QStringLiteral("Icon=") + icon,
                handlerExec(),
                QStringLiteral("MimeType=") + types.join(u';') + u';',
                QStringLiteral("Terminal=false"),
                QStringLiteral("NoDisplay=true")};
    }
}

namespace Sys::Registration {
    QString state(Association what) {
        return (what == Association::Links ? QStringLiteral("v4|") : QStringLiteral("v1|")) + DesktopEntry::program();
    }

    bool inPlace(Association what) {
        return registeredTypes().contains(handledTypes(what).first()) && DesktopEntry::read(handlerEntry()).contains(handlerExec());
    }

    void write(Association what) {
        QStringList types = registeredTypes();
        for (const auto &type : handledTypes(what)) {
            if (!types.contains(type)) types << type;
        }
        DesktopEntry::write(handlerEntry(), handlerLines(types, unpackedIcon()));
        // Desktops look into the cache that this tool makes. Where the tool is missing, there is no cache either. FenOsa does not make
        // itself the default program (xdg-mime): that list belongs to the user.
        QProcess::execute(QStringLiteral("update-desktop-database"), {applicationsFolder()});
    }
}

// A package comes with an entry of its own that starts this very program. An unpacked archive has none.
bool UrlScheme_AutoRegisterByDefault() {
#ifdef FENOSA_DESKTOP_EXEC
    return true;
#else
    const QString program = Sys::DesktopEntry::program();
    for (const auto &entry : QStandardPaths::locateAll(QStandardPaths::ApplicationsLocation, QStringLiteral("FenOsa.desktop"))) {
        for (const auto &line : Sys::DesktopEntry::read(entry)) {
            if (line.startsWith(QStringLiteral("Exec=")) && line.contains(program)) return true;
        }
    }
    return false;
#endif
}
