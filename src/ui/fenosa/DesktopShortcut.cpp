// FenOsa · 2026-12-24 · GPL-3.0
#include "include/ui/fenosa/DesktopShortcut.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#include "include/base/Log.h"
#include "include/sys/windows/Shortcut.h"
#endif

namespace Fenosa::DesktopShortcut {
#ifdef Q_OS_WIN
    namespace {
        // The checks of the whole program name a folder of their own, see docs/dev/TESTING.md.
        QString desktop() {
            const auto trial = qEnvironmentVariable("FENOSA_DESKTOP");
            if (!trial.isEmpty()) return trial;
            if (QCoreApplication::arguments().contains(QStringLiteral("-appdata"))) return {};
            return QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
        }

        QString program() { return QCoreApplication::applicationFilePath(); }

        bool isSame(const QString &a, const QString &b) { return QDir::cleanPath(a).compare(QDir::cleanPath(b), Qt::CaseInsensitive) == 0; }

        // The user may have given a shortcut another name.
        template <typename Wanted>
        QStringList shortcuts(Wanted isWanted) {
            QStringList found;
            const auto folder = desktop();
            if (folder.isEmpty()) return found;
            // System: to Qt a shortcut is a link, and one whose program is gone counts as neither a file nor a folder.
            QDirIterator files(folder, {QStringLiteral("*.lnk")}, QDir::Files | QDir::System);
            while (files.hasNext()) {
                const auto file = files.next();
                if (const auto target = Sys::Shortcut::TargetOf(file); target && isWanted(*target)) found << file;
            }
            return found;
        }

        QStringList own() {
            return shortcuts([](const QString &target) { return isSame(target, program()); });
        }

        QString write(const QString &file) {
            return Sys::Shortcut::Write(file, program(), QCoreApplication::translate("Fenosa::DesktopShortcut", "Открыть Feno"));
        }
    }

    bool isPossible() { return !desktop().isEmpty(); }

    bool exists() { return !own().isEmpty(); }

    QString create() {
        if (!isPossible()) return QCoreApplication::translate("Fenosa::DesktopShortcut", "Рабочий стол не найден.");
        if (exists()) return {};
        const QDir folder(desktop());
        // The shortcut of another copy of Feno that is in use stays.
        for (int n = 1;; ++n) {
            const auto file = folder.filePath(n == 1 ? QStringLiteral("Feno.lnk") : QStringLiteral("Feno %1.lnk").arg(n));
            if (QFileInfo::exists(file)) {
                const auto target = Sys::Shortcut::TargetOf(file);
                if (!target || QFileInfo::exists(*target)) continue;
            }
            return write(file);
        }
    }

    QString remove() {
        for (const auto &file : own()) {
            if (QFile shortcut(file); !shortcut.remove()) return shortcut.errorString();
        }
        return {};
    }

    void repair() {
        const auto name = QFileInfo(program()).fileName();
        const auto lost = shortcuts([&name](const QString &target) {
            const QFileInfo file(target);
            return file.fileName().compare(name, Qt::CaseInsensitive) == 0 && !file.exists();
        });
        for (const auto &file : lost) {
            const auto error = write(file);
            LOG_INFO(QStringLiteral("shortcut %1 led to a folder that is gone: %2").arg(file, error.isEmpty() ? QStringLiteral("corrected") : error));
        }
    }

    bool isInArchive() {
        const auto folder = QDir::cleanPath(QCoreApplication::applicationDirPath()) + u'/';
        const auto temporary = QFileInfo(QDir::tempPath()).canonicalFilePath() + u'/';
        return folder.startsWith(temporary, Qt::CaseInsensitive);
    }
#else
    bool isPossible() { return false; }
    bool exists() { return false; }
    QString create() { return {}; }
    QString remove() { return {}; }
    void repair() {}
    bool isInArchive() { return false; }
#endif
}
