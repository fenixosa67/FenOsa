// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/Database.h"

#include "include/base/Log.h"

#include <3rdparty/SQLiteCpp/include/sqlite3.h>

#include <set>

namespace Configs {
    namespace {
        constexpr int BusyMs = 5000; // how long to wait for the other connection to the same file
        constexpr int CheckpointAfter = 10000;

        // Both have to be reached.
        constexpr qint64 FreeBytesToVacuum = 4 * 1024 * 1024;
        constexpr int FreePercentToVacuum = 50;
        constexpr int PagesPerStep = 1024;
        constexpr int ShrinksInSteps = 2; // PRAGMA auto_vacuum
    }

    Database::Database(const std::string &file, bool shrinks)
        : path(file), db(file, SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE, BusyMs) {
        // First of all: it takes effect only as long as nothing is written, and the journal mode writes.
        if (shrinks) db.exec("PRAGMA auto_vacuum = INCREMENTAL");
        db.exec("PRAGMA foreign_keys = ON");
        db.exec("PRAGMA journal_mode = WAL");
        db.exec("PRAGMA synchronous = NORMAL");
        db.exec("PRAGMA mmap_size = " + std::to_string(64 * 1024 * 1024));
    }

    bool Database::transaction(const std::string &what, const std::function<bool()> &work) {
        const std::lock_guard hold(writing);
        try {
            // Without a commit its end takes everything back.
            SQLite::Transaction changes(db, SQLite::TransactionBehavior::IMMEDIATE);
            if (!work()) return false;
            changes.commit();
        } catch (const std::exception &e) {
            NotifyError(what, e);
            return false;
        }
        countWrites(0);
        return true;
    }

    std::vector<std::string> Database::ensureTable(const std::string &table, std::initializer_list<Column> columns,
                                                   const std::string &constraints, const std::string &options) {
        const std::lock_guard hold(writing);
        std::vector<std::string> added;
        try {
            std::set<std::string> present;
            for (SQLite::Statement names(db, "SELECT name FROM pragma_table_info('" + table + "')"); names.executeStep();)
                present.insert(names.getColumn(0).getString());
            std::string wanted;
            for (const auto &column : columns) {
                const std::string definition = std::string(column.name) + ' ' + column.type;
                wanted += (wanted.empty() ? "" : ", ") + definition;
                if (present.empty() || present.contains(column.name)) continue;
                db.exec("ALTER TABLE " + table + " ADD COLUMN " + definition);
                added.emplace_back(column.name);
            }
            if (present.empty()) db.exec("CREATE TABLE " + table + " (" + wanted + (constraints.empty() ? "" : ", " + constraints) + ") " + options);
        } catch (const std::exception &e) {
            NotifyError("table " + table, e);
        }
        return added;
    }

    std::string Database::placesForRows(int rows, int width) {
        std::string row = "(?";
        for (int i = 1; i < width; ++i) row += ",?";
        row += ')';
        std::string places = row;
        for (int i = 1; i < rows; ++i) places += ',' + row;
        return places;
    }

    void Database::deleteByIds(const std::string &table, const std::string &column, const QList<int> &ids) {
        for (qsizetype done = 0; done < ids.size(); done += IdsPerRead)
            db.exec("DELETE FROM " + table + " WHERE " + column + " IN (" + JoinIds(ids.mid(done, IdsPerRead)) + ")");
        countWrites(static_cast<int>(ids.size()));
    }

    void Database::readByIds(const std::string &select, const QList<int> &ids, const std::function<void(SQLite::Statement &row)> &read) {
        for (qsizetype done = 0; done < ids.size(); done += IdsPerRead) {
            SQLite::Statement rows(db, select + " (" + JoinIds(ids.mid(done, IdsPerRead)) + ")");
            while (rows.executeStep()) read(rows);
        }
    }

    void Database::countWrites(int rows) {
        // In the middle of a transaction it would only fail; the end of the transaction comes here too.
        if ((writes += rows) < CheckpointAfter || sqlite3_get_autocommit(db.getHandle()) == 0) return;
        writes = 0;
        checkpoint();
    }

    void Database::checkpoint() {
        try {
            db.exec("PRAGMA wal_checkpoint(TRUNCATE)");
        } catch (const std::exception &e) {
            LOG_WARN(QStringLiteral("DB WAL checkpoint skipped: %1").arg(QString::fromUtf8(e.what())));
        }
    }

    void Database::RunMaintenance() {
        checkpoint();
        try {
            const auto number = [this](const char *pragma) { return qint64(db.execAndGet(pragma).getInt64()); };
            const auto freePages = number("PRAGMA freelist_count");
            if (freePages * number("PRAGMA page_size") < FreeBytesToVacuum) return;
            if (freePages * 100 < number("PRAGMA page_count") * FreePercentToVacuum) return;
            if (number("PRAGMA auto_vacuum") == ShrinksInSteps) db.exec("PRAGMA incremental_vacuum(" + std::to_string(PagesPerStep) + ")");
            else db.exec("VACUUM");
        } catch (const std::exception &e) {
            LOG_WARN(QStringLiteral("DB VACUUM check skipped: %1").arg(QString::fromUtf8(e.what()))); // the next start tries again
            return;
        }
        checkpoint(); // only this makes the file smaller
    }
}
