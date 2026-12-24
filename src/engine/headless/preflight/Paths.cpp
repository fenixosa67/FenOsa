// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Paths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

namespace Headless::Preflight {
    QString shown(const QString &path) {
        return QDir::toNativeSeparators(path);
    }

    QString forCommand(const QString &path) {
        const auto text = shown(path);
#ifdef Q_OS_WIN
        return text.contains(QLatin1Char(' ')) ? QLatin1Char('"') + text + QLatin1Char('"') : text;
#else
        const bool harmless = !text.isEmpty() && std::all_of(text.begin(), text.end(), [](QChar letter) {
            return letter.isLetterOrNumber() || QStringLiteral("_@%+=:,./-").contains(letter);
        });
        if (harmless) return text;
        // Nothing has a meaning between single quotes, except the quote that ends them.
        auto inside = text;
        inside.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
        return QLatin1Char('\'') + inside + QLatin1Char('\'');
#endif
    }

    bool mayWrite(const QString &path) {
#ifdef Q_OS_UNIX
        return ::access(QFile::encodeName(path).constData(), W_OK | X_OK) == 0;
#else
        // Otherwise Qt knows only the read-only attribute and not the rights.
        const QNtfsPermissionCheckGuard permissions;
        return QFileInfo(path).isWritable();
#endif
    }

    QString nearestExisting(const QString &path) {
        for (auto candidate = QDir::cleanPath(path);;) {
            if (QFileInfo::exists(candidate)) return candidate;
            const auto parent = QFileInfo(candidate).path();
            if (parent.isEmpty() || parent == candidate) return {};
            candidate = parent;
        }
    }

    bool mayCreateIn(const QString &folder) {
        const auto place = nearestExisting(folder);
        return !place.isEmpty() && QFileInfo(place).isDir() && mayWrite(place);
    }
} // namespace Headless::Preflight
