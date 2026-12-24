// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/UrlScheme.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QProcess>

// The links and the kinds of files stand in the bundle's own Info.plist. macOS only has to notice that the bundle is somewhere else
// now; it does not mix up two copies, because it knows them by their paths.

namespace {
    // <name>.app, two folders above the program; empty when the program does not run from a bundle.
    QString ownBundle() {
        const QString folder = QDir(QCoreApplication::applicationDirPath() + QStringLiteral("/../..")).absolutePath();
        return folder.endsWith(QStringLiteral(".app")) ? folder : QString();
    }
}

namespace Sys::Registration {
    QString state(Association what) {
        const QString bundle = ownBundle();
        // Files need nothing at run time.
        return what == Association::Links && !bundle.isEmpty() ? QStringLiteral("v2|") + bundle : QString();
    }

    bool inPlace(Association) { return true; }

    void write(Association) {
        const QString bundle = ownBundle();
        if (bundle.isEmpty()) return;
        QProcess::execute(QStringLiteral("/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister"),
                          {QStringLiteral("-f"), bundle});
    }
}

bool UrlScheme_AutoRegisterByDefault() { return true; }
