// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/DbErrors.h"

#include <3rdparty/SQLiteCpp/include/SQLiteCpp.h>

#include <QByteArray>
#include <QList>
#include <QString>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

namespace Configs {
    constexpr int MaxBoundValues = 1500; // in one statement
    constexpr int IdsPerRead = 4096;

    // "1,2,3", to stand in a statement between brackets.
    template<typename Ids>
    std::string JoinIds(const Ids &ids) {
        std::string text;
        for (const int id : ids) text += (text.empty() ? "" : ",") + std::to_string(id);
        return text;
    }

    inline QString TextOf(SQLite::Statement &row, int column) {
        return QString::fromUtf8(row.getColumn(column).getText());
    }

    struct Column {
        const char *name;
        const char *type; // with its constraints, as in CREATE TABLE
    };

    // A connection to a database file. Any thread may use it. What throws is meant for a transaction, which then fails as a whole;
    // the other functions tell the user about the failure themselves.
    class Database {
    public:
        // `shrinks`: a new file gives its free pages back in small steps instead of being written anew.
        explicit Database(const std::string &path, bool shrinks = false);

        [[nodiscard]] const std::string &Path() const { return path; }

        // A transaction belongs to the connection, not to a thread, so hold this for writing, and for reading what another thread
        // may be replacing. The locks of the repositories come before it.
        std::recursive_mutex &WriteMutex() { return writing; }

        SQLite::Database &raw() { return db; }

        // All or nothing. When `work` returns false or throws, nothing is changed; an exception is reported as a failure of `what`.
        bool transaction(const std::string &what, const std::function<bool()> &work);

        // Creates the table, or adds the columns that one from an older version does not have yet. Returns the names of those added.
        // `options` stand after the closing bracket.
        std::vector<std::string> ensureTable(const std::string &table, std::initializer_list<Column> columns,
                                             const std::string &constraints = {}, const std::string &options = {});

        // A statement with its values, ready for its first step.
        template<typename... Values>
        std::unique_ptr<SQLite::Statement> queryThrow(const std::string &sql, const Values &...values) {
            auto statement = std::make_unique<SQLite::Statement>(db, sql);
            bind(*statement, values...);
            return statement;
        }

        // Null after a failure.
        template<typename... Values>
        std::unique_ptr<SQLite::Statement> query(const std::string &sql, const Values &...values) {
            try {
                return queryThrow(sql, values...);
            } catch (const std::exception &e) {
                NotifyError(sql, e);
                return nullptr;
            }
        }

        // Both return the number of changed rows; -1 after a failure. They wait for a transaction of another thread to end: otherwise
        // the change would belong to it, and go when it fails.
        template<typename... Values>
        int execThrow(const std::string &sql, const Values &...values) {
            const std::lock_guard hold(writing);
            const int changed = queryThrow(sql, values...)->exec();
            countWrites(1);
            return changed;
        }

        template<typename... Values>
        int exec(const std::string &sql, const Values &...values) {
            try {
                return execThrow(sql, values...);
            } catch (const std::exception &e) {
                NotifyError(sql, e);
                return -1;
            }
        }

        // Runs a prepared statement once more, with other values. Throws; the caller counts the writes.
        template<typename... Values>
        static int execAgain(SQLite::Statement &statement, const Values &...values) {
            statement.reset();
            bind(statement, values...);
            return statement.exec();
        }

        // Many rows with few statements. `insert` is the statement up to VALUES, `row` makes a tuple of the values of one item. Throws.
        template<typename Items, typename Row>
        void insertRows(const std::string &insert, const Items &items, Row row) {
            using Values = std::decay_t<decltype(row(*std::begin(items)))>;
            constexpr int width = std::tuple_size_v<Values>;
            constexpr qint64 most = MaxBoundValues / width;
            auto item = std::begin(items);
            for (qint64 left = std::distance(item, std::end(items)); left > 0; left -= most) {
                const int rows = static_cast<int>(std::min(left, most));
                SQLite::Statement statement(db, insert + " VALUES " + placesForRows(rows, width));
                for (int i = 0; i < rows; ++i, ++item)
                    std::apply([&](const auto &...values) { bindFrom(statement, i * width, values...); }, row(*item));
                statement.exec();
                countWrites(rows);
            }
        }

        // Throws.
        void deleteByIds(const std::string &table, const std::string &column, const QList<int> &ids);

        // Calls `read` for every row found. `select` is the statement up to the brackets after IN. Throws.
        void readByIds(const std::string &select, const QList<int> &ids, const std::function<void(SQLite::Statement &row)> &read);

        // After enough writes the log of the database goes into its file. Only for writes made with a statement of queryThrow.
        void countWrites(int rows);

        // Moves the log into the file. It is no loss when that has to wait.
        void checkpoint();

        // Slow: also gives the disk space of deleted rows back when there is much of it.
        void RunMaintenance();

    private:
        template<typename Value>
        struct IsOptional : std::false_type {};
        template<typename Value>
        struct IsOptional<std::optional<Value>> : std::true_type {};

        std::string path;
        SQLite::Database db;
        std::atomic<int> writes{0};
        std::recursive_mutex writing;

        static std::string placesForRows(int rows, int width);

        template<typename... Values>
        static void bindFrom(SQLite::Statement &statement, int before, const Values &...values) {
            (bindOne(statement, ++before, values), ...);
        }

        template<typename... Values>
        static void bind(SQLite::Statement &statement, const Values &...values) {
            bindFrom(statement, 0, values...);
        }

        // SQLite knows one kind of whole numbers, and what each platform calls int64_t is not the same type.
        template<typename Value>
        static void bindOne(SQLite::Statement &statement, int place, const Value &value) {
            if constexpr (std::is_integral_v<Value> || std::is_enum_v<Value>) statement.bind(place, static_cast<std::int64_t>(value));
            else if constexpr (std::is_same_v<Value, QString> || std::is_same_v<Value, QByteArray>) statement.bind(place, value.toStdString());
            else if constexpr (IsOptional<Value>::value) value ? bindOne(statement, place, *value) : statement.bind(place); // NULL
            else statement.bind(place, value);
        }
    };
}
