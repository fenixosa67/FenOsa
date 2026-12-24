// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/OpenFailure.h"

#include "include/database/DbErrors.h"
#include "include/engine/app/ExitCodes.h"

#include <QDir>

#include <3rdparty/SQLiteCpp/include/sqlite3.h>

namespace Headless {
    namespace {
        // The database that this user has no right to read and write, or nothing. A damaged one with the statistics is simply
        // replaced, but not even that works without the right.
        QString databaseWithoutRights(const QDir &folder) {
            for (const auto &name : {QStringLiteral("fenosa.db"), QStringLiteral("fenosa_stats.db")}) {
                if (const auto path = folder.absoluteFilePath(name); Configs::DbFilesDenied(path)) return path;
            }
            return {};
        }

        QString adviceFor(const QString &file, bool aboutRights) {
            if (aboutRights) return QStringLiteral("make %1 and its -wal and -shm files writable by the user FenOsa runs as").arg(file);
            return QStringLiteral("move %1 and its -wal and -shm files aside to start with an empty database, or restore them from a "
                                  "file backup; if the API listener came from the settings, pass --api-listen until the restore").arg(file);
        }
    } // namespace

    OpenFailure OpenFailure::of(const std::exception &problem, const QString &configFolder) {
        const auto error = Configs::DescribeDbError(problem);
        const auto reason = QString::fromLocal8Bit(problem.what());
        const QDir folder(configFolder);
        const bool cannotOpen = error.primary() == SQLITE_CANTOPEN;
        const bool aboutRights = cannotOpen || error.primary() == SQLITE_READONLY;
        const auto forbidden = aboutRights ? databaseWithoutRights(folder) : QString();

        // "Cannot open" has other causes, too, and some of them pass.
        if (!Configs::IsFatalDbError(error) && !(cannotOpen && !forbidden.isEmpty())) {
            return {Engine::ExitCode::Fatal,
                    QStringLiteral("could not open the database in %1: %2").arg(QDir::toNativeSeparators(configFolder), reason)};
        }
        const auto file = QDir::toNativeSeparators(forbidden.isEmpty() ? folder.absoluteFilePath(QStringLiteral("fenosa.db")) : forbidden);
        return {Engine::ExitCode::Config,
                QStringLiteral("the database %1 is unusable (%2); %3").arg(file, reason, adviceFor(file, aboutRights))};
    }
} // namespace Headless
