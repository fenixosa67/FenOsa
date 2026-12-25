// FenOsa · 2026-12-25 · GPL-3.0
#include "include/startup/Removal.h"

#ifdef Q_OS_WIN
#include "include/startup/FolderLock.h"
#include "include/sys/AutoRun.hpp"
#include "include/sys/SystemProxy.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>

#include <string_view>

namespace Fenosa {
    void takeBackBeforeRemoval(int argc, char *argv[]) {
        if (argc != 3 || std::string_view(argv[2]) != "uninstall") return;
        QCoreApplication app(argc, argv);
        AutoRun_SetEnabled(false);

        // The folder that DataFolder::choose() takes without an option, but it is not created here.
        QCoreApplication::setApplicationName(QStringLiteral("FenOsa"));
        const QDir data(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));
        const auto config = data.absoluteFilePath(QStringLiteral("config"));
        if (!QDir(config).exists()) return;
        // Taken: another copy of the program, in a folder of its own, is running and the proxy is in use.
        FolderLock lock;
        if (lock.take(config, QStringLiteral("uninstall")) == FolderLock::Result::Taken && QDir::setCurrent(config)) SystemProxy_RecoverAfterCrash();
        // The folder may be deleted next.
        QDir::setCurrent(QCoreApplication::applicationDirPath());
    }
} // namespace Fenosa
#endif
