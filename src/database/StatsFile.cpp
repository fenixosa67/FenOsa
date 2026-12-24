// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/StatsFile.h"

#include "include/base/Log.h"
#include "include/database/DbErrors.h"

#include <3rdparty/SQLiteCpp/include/SQLiteCpp.h>
#include <3rdparty/SQLiteCpp/include/sqlite3.h>

#include <QDateTime>
#include <QFile>
#include <QFileInfo>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        // Why the file cannot be used; empty when it can, or when the trouble may pass by itself.
        QString troubleWith(const QString &path) {
            try {
                const SQLite::Database probe(path.toStdString(), SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
                SQLite::Statement(probe, "PRAGMA schema_version").executeStep(); // nothing is read from the file before this
                // SQLite opens a protected file without a word.
                if (sqlite3_db_readonly(probe.getHandle(), "main") == 1) return u"the file is not writable"_s;
            } catch (const std::exception &e) {
                const auto error = DescribeDbError(e);
                if (IsFatalDbError(error)) return QString::fromStdString(error.what);
                // Left by another user, for example by a run as root.
                if (error.primary() == SQLITE_CANTOPEN && DbFilesDenied(path)) return u"this user cannot read or write it"_s;
            }
            return {};
        }

        // The old file stays, for whoever wants to look at it.
        void putAside(const QString &path) {
            const QString aside = path + ".broken-"_L1 + QDateTime::currentDateTime().toString(u"yyyyMMdd-HHmmss"_s);
            for (const auto suffix : {""_L1, "-wal"_L1, "-shm"_L1}) {
                const QString file = path + suffix;
                if (!QFile::exists(file) || QFile::rename(file, aside + suffix) || QFile::remove(file)) continue;
                LOG_WARN(u"could not put %1 aside"_s.arg(file));
            }
        }
    }

    std::string UsableStatsFile(const std::string &mainFile) {
        const QString path = QFileInfo(QString::fromStdString(mainFile)).absolutePath() + "/fenosa_stats.db"_L1;
        const QString asked = QString::fromStdString(DbRebuildMarkerPath(path.toStdString()));
        const QString trouble = QFile::exists(asked) ? u"the previous session asked for a rebuild"_s : troubleWith(path);
        if (!trouble.isEmpty()) {
            LOG_WARN(u"recreating %1: %2"_s.arg(path, trouble));
            putAside(path);
            QFile::remove(asked);
        }
        return path.toStdString();
    }
}
