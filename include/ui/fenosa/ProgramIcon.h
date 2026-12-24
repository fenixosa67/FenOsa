#pragma once
#include <QFileIconProvider>
#ifdef Q_OS_MACOS
#include "include/sys/macos/MacOS.h"
#endif

namespace Fenosa {
    inline QString iconSource(const QString &path) {
#ifdef Q_OS_MACOS
        const auto i = path.indexOf(".app/", 0, Qt::CaseInsensitive);
        if (i >= 0) return path.left(i + 4);
#endif
        return path;
    }

    inline QIcon programIcon(const QString &source) {
        const QFileInfo file(source);
        if (!file.exists()) return {};
#ifdef Q_OS_MACOS
        return Mac_ProgramIcon(file.filePath());
#else
        static QFileIconProvider provider;
        return provider.icon(file);
#endif
    }
}
