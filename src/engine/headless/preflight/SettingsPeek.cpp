// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/SettingsPeek.h"

#include "include/database/DbErrors.h"
#include "include/database/SettingsSchema.h"

#include <QFileInfo>
#include <QStringList>
#include <QUrl>

#include <exception>
#include <string>

#include <3rdparty/SQLiteCpp/include/SQLiteCpp.h>
#include <3rdparty/SQLiteCpp/include/sqlite3.h>

namespace Headless::Preflight {
    namespace {
        constexpr int peekBusyMs = 2000;

        // Only these, so that a damaged place elsewhere in the table does not matter. They are the names in the database.
        QString queryForChecks() {
            static const QStringList keys{
                QStringLiteral("remote_api_enable"), QStringLiteral("remote_api_lan"), QStringLiteral("remote_api_port"), QStringLiteral("remote_api_key"),
                QStringLiteral("disable_mixed_inbound"), QStringLiteral("random_inbound_port"), QStringLiteral("inbound_address"),
                QStringLiteral("inbound_socks_port"), QStringLiteral("core_dns_in_port"), QStringLiteral("core_box_clash_api"),
                QStringLiteral("core_box_clash_listen_addr"), QStringLiteral("core_box_api_port"), QStringLiteral("tun_mode_enabled"),
                QStringLiteral("vpn_tun_ipv4_cidr"), QStringLiteral("kill_switch"),
            };
            return QStringLiteral("SELECT key, value FROM settings WHERE key IN ('") + keys.join(QStringLiteral("', '")) + QStringLiteral("')");
        }

        Configs::SettingsValues readRows(SQLite::Database &database) {
            Configs::SettingsValues settings;
            SQLite::Statement rows(database, queryForChecks().toStdString());
            while (rows.executeStep()) {
                const auto *key = Configs::SettingsSchema::Find(QString::fromUtf8(rows.getColumn(0).getText()));
                if (key != nullptr) Configs::SettingsSchema::Parse(settings, *key, QString::fromUtf8(rows.getColumn(1).getText()));
            }
            return settings;
        }

        // name: a path, or a URI together with the flag for it.
        SettingsPeek peekThrough(const std::string &name, int flags) {
            using Outcome = SettingsPeek::Outcome;
            try {
                SQLite::Database database(name, SQLite::OPEN_READONLY | flags, peekBusyMs);
                if (!database.tableExists("settings")) return {Outcome::NothingSaved, {}, {}};
                return {Outcome::Read, {}, readRows(database)};
            } catch (const std::exception &problem) {
                const int kind = Configs::DescribeDbError(problem).primary();
                const bool damaged = kind == SQLITE_CORRUPT || kind == SQLITE_NOTADB;
                return {damaged ? Outcome::Damaged : Outcome::Unreadable, QString::fromUtf8(problem.what()), {}};
            }
        }

        // The file alone, as if nobody ever wrote to it. What is still in the log next to it stays unseen.
        SettingsPeek peekAtFileAlone(const QUrl &file) {
            return peekThrough(file.toEncoded().toStdString() + "?immutable=1", SQLite::OPEN_URI);
        }

        // Reading creates a missing -wal or -shm, which would belong to root when root asks. Next to an empty database it even
        // deletes the -wal. So the log is used only when all of that is there already.
        bool canUseLog(const QString &databaseFile) {
            return QFileInfo(databaseFile).size() > 0 && QFileInfo::exists(databaseFile + QStringLiteral("-wal")) &&
                   QFileInfo::exists(databaseFile + QStringLiteral("-shm"));
        }
    } // namespace

    SettingsPeek SettingsPeek::into(const QString &databaseFile) {
        const bool withLog = canUseLog(databaseFile);
        SettingsPeek first{Outcome::Unreadable, QStringLiteral("a network path is not read without the write-ahead log"), {}};
        if (withLog) first = peekThrough(databaseFile.toStdString(), 0);
        if (first.outcome == Outcome::Read || first.outcome == Outcome::NothingSaved) return first;
        // SQLite takes no URI with the name of a computer in it.
        const auto file = QUrl::fromLocalFile(QFileInfo(databaseFile).absoluteFilePath());
        return file.host().isEmpty() ? peekAtFileAlone(file) : first;
    }
} // namespace Headless::Preflight
