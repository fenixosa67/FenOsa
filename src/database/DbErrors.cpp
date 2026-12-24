// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/DbErrors.h"

#include "include/base/Log.h"
#include "include/base/Notice.h"

#include <3rdparty/SQLiteCpp/include/SQLiteCpp.h>
#include <3rdparty/SQLiteCpp/include/sqlite3.h>

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QObject>

#include <mutex>
#include <unordered_map>
#include <utility>

#ifdef Q_OS_UNIX
#include <cerrno>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        constexpr int LoggedAtOnce = 3;
        constexpr qint64 LogAgainMs = 60 * 1000;
        constexpr qint64 ShowAgainMs = 10 * 60 * 1000;
        constexpr size_t LongestName = 200;

        struct Trouble {
            int times = 0;
            int unlogged = 0;
            QElapsedTimer logged;
            QElapsedTimer shown;
        };

        std::mutex troublesLock;
        std::unordered_map<std::string, Trouble> troubles;

        bool denied(const QString &path) {
#ifdef Q_OS_UNIX
            return ::access(QFile::encodeName(path).constData(), R_OK | W_OK) != 0 && (errno == EACCES || errno == EPERM);
#else
            const auto closed = [&path] {
                const QFileInfo file(path);
                return !file.isReadable() || !file.isWritable();
            };
            if (closed()) return true; // the read-only attribute, which the next check does not look at
#if defined(Q_OS_WIN)
            const QNtfsPermissionCheckGuard permissions;
            return closed();
#else
            return false;
#endif
#endif
        }
    }

    int DbError::primary() const {
        const int result = extended > 0 ? extended : code;
        return result < 0 ? result : result & 0xff;
    }

    DbError DescribeDbError(const std::exception &e) {
        DbError error{.what = e.what()};
        if (const auto *sqlite = dynamic_cast<const SQLite::Exception *>(&e)) {
            error.code = sqlite->getErrorCode();
            error.extended = sqlite->getExtendedErrorCode();
        }
        return error;
    }

    bool IsFatalDbError(const DbError &error) {
        const int kind = error.primary();
        return kind == SQLITE_READONLY || kind == SQLITE_CORRUPT || kind == SQLITE_NOTADB;
    }

    bool DbFilesDenied(const QString &path) {
        if (!QFileInfo::exists(path)) return false;
        for (const auto &file : {path, path + "-wal"_L1, path + "-shm"_L1})
            if (QFileInfo::exists(file) && denied(file)) return true;
        return false;
    }

    std::string DbRebuildMarkerPath(const std::string &path) {
        return path + ".rebuild";
    }

    void NotifyError(const std::string &what, const DbError &error) {
        const auto name = what.substr(0, LongestName);
        const auto due = [](QElapsedTimer &last, qint64 pause) {
            if (last.isValid() && !last.hasExpired(pause)) return false;
            last.start();
            return true;
        };
        bool log = false, show = false;
        int times = 0, unlogged = 0;
        {
            const std::lock_guard hold(troublesLock);
            auto &trouble = troubles[name];
            times = ++trouble.times;
            log = due(trouble.logged, LogAgainMs) || times <= LoggedAtOnce;
            show = due(trouble.shown, ShowAgainMs);
            unlogged = log ? std::exchange(trouble.unlogged, 0) : ++trouble.unlogged;
        }

        const auto subject = QString::fromStdString(name);
        auto reason = QString::fromStdString(error.what);
        if (error.code >= 0) reason += u" [sqlite %1/%2]"_s.arg(error.code).arg(error.extended);
        if (log) {
            const auto quiet = unlogged > 0 ? u", %1 suppressed"_s.arg(unlogged) : QString();
            LOG_ERROR(u"DB error in %1: %2 (occurrence %3%4)"_s.arg(subject, reason, QString::number(times), quiet));
        }
        if (show)
            PostNotice({NoticeLevel::Error, QObject::tr("Database error"),
                        QObject::tr("%1 failed: %2. Details are in the log file.").arg(subject, reason)});
    }

    void NotifyError(const std::string &what, const std::exception &e) {
        NotifyError(what, DescribeDbError(e));
    }
}
