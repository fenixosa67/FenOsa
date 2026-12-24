// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/BackupDatabase.h"

#include "include/configs/common/Protocols.h"
#include "include/database/Database.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/services/BackupArchive.h"
#include "include/validation/Validation.h"

#include <QFile>
#include <QJsonDocument>
#include <QStringList>
#include <QUrl>

#include <algorithm>
#include <exception>

namespace Engine {
    namespace {
        constexpr int backupProblemsShown = 3;

        // What a refusal names: the first few, and how many there are besides.
        class BackupOffenders {
        public:
            void add(const QString &what) {
                if (shown.size() < backupProblemsShown) shown << what;
                else ++more;
            }

            [[nodiscard]] bool isEmpty() const { return shown.isEmpty(); }

            [[nodiscard]] QString text() const {
                return shown.join(QStringLiteral(", ")) + (more == 0 ? QString() : QStringLiteral(" and %1 more").arg(more));
            }

        private:
            QStringList shown;
            int more = 0;
        };

        // Rows with an address from which FenOsa loads something by itself.
        const struct BackupAddresses {
            bool Configs::BackupParts::*part;
            const char *table;
            QStringList needs; // databases of older versions do not have these columns
            const char *select; // id, name, address, whether the address is in use
            QLatin1String kind;
            QLatin1String address;
        } backupAddresses[] = {
            {&Configs::BackupParts::profiles, "groups", {QStringLiteral("url")}, "SELECT id, name, url, 1 FROM groups",
             QLatin1String("group"), QLatin1String("subscription URL")},
            {&Configs::BackupParts::routes, "route_profiles", {QStringLiteral("is_remote"), QStringLiteral("remote_url")},
             "SELECT id, name, remote_url, is_remote FROM route_profiles", QLatin1String("routing profile"), QLatin1String("remote URL")},
        };

        QStringList backupColumns(SQLite::Database &db, const char *table) {
            QStringList columns;
            SQLite::Statement rows(db, std::string("PRAGMA table_info(") + table + ")");
            while (rows.executeStep()) columns << Configs::TextOf(rows, 1);
            return columns;
        }

        // `"Name"`, or `profile 5` for one without a name.
        QString backupRowName(const QString &name, QLatin1String kind, int id) {
            const auto shown = name.simplified().left(60);
            return shown.isEmpty() ? QStringLiteral("%1 %2").arg(kind).arg(id) : u'"' + shown + u'"';
        }

        bool hasWebScheme(const QString &address) {
            const auto scheme = QUrl(address, QUrl::TolerantMode).scheme();
            return scheme == QLatin1String("http") || scheme == QLatin1String("https");
        }

        void findForeignServers(SQLite::Database &db, BackupOffenders &offenders) {
            if (backupColumns(db, "profiles").isEmpty()) return;
            SQLite::Statement rows(db, "SELECT id, type, name, outbound_json FROM profiles");
            while (rows.executeStep()) {
                // Built as ProfilesRepo builds it, so that this looks at what would run later.
                const auto type = Configs::TextOf(rows, 1);
                const auto profile = Configs::ProfilesRepo::NewProfile(type);
                auto &server = *profile->outbound;
                if (const auto json = QJsonDocument::fromJson(Configs::TextOf(rows, 3).toUtf8()); json.isObject())
                    server.readSaved(json.object());
                const auto name = backupRowName(server.name.isEmpty() ? Configs::TextOf(rows, 2) : server.name, QLatin1String("profile"),
                                                rows.getColumn(0).getInt());

                if (Configs::Protocols::Is(type, Configs::Protocols::RunsProgram)) {
                    offenders.add(QStringLiteral("Extra Core profile ") + name);
                    continue;
                }
                Validation::Issues issues;
                server.dropForeign(issues);
                if (issues.isEmpty()) continue;
                const auto field = issues.first().field;
                offenders.add(QStringLiteral("profile ") + name + (field.isEmpty() ? QString() : QStringLiteral(" (it sets %1)").arg(field)));
            }
        }

        void findForeignAddresses(SQLite::Database &db, const BackupAddresses &where, BackupOffenders &offenders) {
            const auto columns = backupColumns(db, where.table);
            if (!std::ranges::all_of(where.needs, [&columns](const QString &name) { return columns.contains(name); })) return;
            SQLite::Statement rows(db, where.select);
            while (rows.executeStep()) {
                const auto address = Configs::TextOf(rows, 2).trimmed();
                if (rows.getColumn(3).getInt() == 0 || address.isEmpty() || hasWebScheme(address)) continue;
                offenders.add(QStringLiteral("%1 %2 (its %3 is not http or https)")
                                  .arg(where.kind, backupRowName(Configs::TextOf(rows, 1), where.kind, rows.getColumn(0).getInt()), where.address));
            }
        }
    }

    BackupDatabase::BackupDatabase(const QString &purpose) : file(BackupArchive::TempPath(purpose)) {}

    BackupDatabase::~BackupDatabase() {
        // SQLite may leave its journals behind.
        for (const auto *ending : {"", "-wal", "-shm", "-journal"}) QFile::remove(file + QLatin1String(ending));
    }

    std::optional<QByteArray> BackupDatabase::content() const {
        QFile source(file);
        if (!source.open(QIODevice::ReadOnly)) return std::nullopt;
        auto data = source.readAll();
        if (source.error() != QFileDevice::NoError) return std::nullopt;
        return data;
    }

    QString BackupDatabase::take(const QByteArray &data) const {
        QFile target(file);
        if (!target.open(QIODevice::WriteOnly) || target.write(data) != data.size() || !target.flush())
            return QStringLiteral("Failed to create temporary file for restore.");
        target.close();
        const auto found = problems();
        return found.isEmpty() ? QString() : QStringLiteral("The backup's database is damaged: %1").arg(found);
    }

    QString BackupDatabase::problems() const {
        try {
            SQLite::Database db(path(), SQLite::OPEN_READWRITE);
            SQLite::Statement check(db, "PRAGMA quick_check");
            QStringList found;
            while (found.size() < backupProblemsShown && check.executeStep()) found << Configs::TextOf(check, 0);
            if (found.isEmpty()) return QStringLiteral("the integrity check returned nothing");
            return found == QStringList{QStringLiteral("ok")} ? QString() : found.join(QStringLiteral("; "));
        } catch (const std::exception &e) {
            return QString::fromUtf8(e.what());
        }
    }

    QString BackupDatabase::refusalForRemote(const Configs::BackupParts &parts) const {
        BackupOffenders offenders;
        try {
            SQLite::Database db(path(), SQLite::OPEN_READONLY);
            if (parts.profiles) findForeignServers(db, offenders);
            for (const auto &addresses : backupAddresses)
                if (parts.*addresses.part) findForeignAddresses(db, addresses, offenders);
        } catch (const std::exception &e) {
            return QStringLiteral("The archive's database could not be checked (%1); restore this archive from FenOsa's window instead")
                .arg(QString::fromUtf8(e.what()));
        }
        if (offenders.isEmpty()) return {};
        return QStringLiteral("The archive holds what FenOsa does not accept from a remote client: %1; "
                              "restore this archive from FenOsa's window instead").arg(offenders.text());
    }
}
