// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

#include <exception>
#include <string>

namespace Configs {
    struct DbError {
        std::string what;
        int code = -1; // SQLite's result, -1 when the exception is not SQLite's
        int extended = -1;

        // The kind of the error without its details: SQLITE_CANTOPEN and so on, or a negative number.
        [[nodiscard]] int primary() const;
    };

    DbError DescribeDbError(const std::exception &e);

    // Read-only, damaged or not a database: another try cannot help.
    bool IsFatalDbError(const DbError &error);

    // This user may not read and write an existing database file or one of the two files next to it.
    bool DbFilesDenied(const QString &path);

    // A file with this name asks the next start to begin the database anew.
    std::string DbRebuildMarkerPath(const std::string &path);

    // Tells the user and the log that `what`, a statement or the name of a step, failed. The same trouble is told again only
    // after a while, however often it comes back.
    void NotifyError(const std::string &what, const DbError &error);
    void NotifyError(const std::string &what, const std::exception &e);
}
