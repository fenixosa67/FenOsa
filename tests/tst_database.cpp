// FenOsa · 2026-12-23 · GPL-3.0
// The connection to the database file, and backups of some of its parts.
#include "include/base/Notice.h"
#include "include/database/Database.h"
#include "include/database/PartialCopy.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>
#include <stdexcept>
#include <thread>

using namespace Configs;
using namespace Qt::StringLiterals;

namespace {
    // The columns that a backup looks at, as the program has them.
    constexpr const char *Tables[] = {
        "CREATE TABLE entity_ids (profile_last_id INTEGER NOT NULL DEFAULT 0, group_last_id INTEGER NOT NULL DEFAULT 0,"
        " route_profile_last_id INTEGER NOT NULL DEFAULT 0, otp_profile_last_id INTEGER NOT NULL DEFAULT 0,"
        " ip_list_last_id INTEGER NOT NULL DEFAULT 0, ip_scan_last_id INTEGER NOT NULL DEFAULT 0)",
        "INSERT INTO entity_ids (profile_last_id) VALUES (0)",
        "CREATE TABLE groups (id INTEGER PRIMARY KEY, name TEXT, route_id INTEGER NOT NULL DEFAULT -1)",
        "CREATE TABLE groups_order (group_id INTEGER PRIMARY KEY, display_order INTEGER)",
        "CREATE TABLE profiles (id INTEGER PRIMARY KEY, name TEXT, gid INTEGER NOT NULL, added TEXT NOT NULL DEFAULT 'new',"
        " FOREIGN KEY(gid) REFERENCES groups(id) ON DELETE CASCADE)",
        "CREATE TABLE route_profiles (id INTEGER PRIMARY KEY, name TEXT, source_gid INTEGER NOT NULL DEFAULT -1)",
        "CREATE TABLE route_rules (route_profile_id INTEGER NOT NULL, rule_order INTEGER NOT NULL, name TEXT,"
        " PRIMARY KEY(route_profile_id, rule_order), FOREIGN KEY(route_profile_id) REFERENCES route_profiles(id) ON DELETE CASCADE)",
        "CREATE TABLE settings (key TEXT PRIMARY KEY, value TEXT NOT NULL)",
        "CREATE TABLE markers (key TEXT PRIMARY KEY)",
        "CREATE TABLE otp_profiles (id INTEGER PRIMARY KEY, name TEXT)",
        "CREATE TABLE ip_lists (id INTEGER PRIMARY KEY, name TEXT)",
        "CREATE TABLE ip_list_entries (list_id INTEGER, value TEXT)",
        "CREATE TABLE ip_scans (id INTEGER PRIMARY KEY, name TEXT)",
    };

    // Every row of this side carries `label`, and every id is `first` or the one after it.
    void fill(Database &db, const std::string &label, int first) {
        for (const auto *sql : Tables) db.execThrow(sql);
        for (const int id : {first, first + 1}) {
            db.execThrow("INSERT INTO groups (id, name, route_id) VALUES (?, ?, ?)", id, label, first);
            db.execThrow("INSERT INTO groups_order (group_id, display_order) VALUES (?, ?)", id, -id);
            db.execThrow("INSERT INTO profiles (id, name, gid) VALUES (?, ?, ?)", id, label, id);
            db.execThrow("INSERT INTO route_profiles (id, name, source_gid) VALUES (?, ?, ?)", id, label, first);
            for (int order = 0; order < 3; ++order)
                db.execThrow("INSERT INTO route_rules (route_profile_id, rule_order, name) VALUES (?, ?, ?)", id, order,
                             label + std::to_string(order));
        }
        db.execThrow("INSERT INTO otp_profiles (id, name) VALUES (?, ?)", first, label);
        db.execThrow("INSERT INTO ip_lists (id, name) VALUES (?, ?)", first, label);
        db.execThrow("INSERT INTO ip_list_entries (list_id, value) VALUES (?, ?)", first, label);
        db.execThrow("INSERT INTO ip_scans (id, name) VALUES (?, ?)", first, label);
        db.execThrow("INSERT INTO markers (key) VALUES (?)", label);
        for (const auto *key : {"remember_id", "current_group", "current_route_id"})
            db.execThrow("INSERT INTO settings (key, value) VALUES (?, ?)", key, std::to_string(first + 1));
        db.execThrow("INSERT INTO settings (key, value) VALUES ('theme', ?)", label);
        db.execThrow("INSERT INTO settings (key, value) VALUES ('device_id', ?)", label + "-device");
        db.execThrow("UPDATE entity_ids SET profile_last_id = ?, group_last_id = ?, route_profile_last_id = ?, otp_profile_last_id = ?,"
                     " ip_list_last_id = ?, ip_scan_last_id = ?", first + 5, first + 5, first + 5, first + 5, first + 5, first + 5);
    }

    QString text(Database &db, const std::string &sql) {
        const auto query = db.queryThrow(sql);
        QStringList rows;
        while (query->executeStep()) {
            QStringList row;
            for (int i = 0; i < query->getColumnCount(); ++i) row << QString::fromUtf8(query->getColumn(i).getText());
            rows << row.join(u' ');
        }
        return rows.join(u',');
    }

    QString setting(Database &db, const std::string &key) {
        return text(db, "SELECT value FROM settings WHERE key = '" + key + "'");
    }

    constexpr BackupParts Everything{.profiles = true, .routes = true, .settings = true, .otp = true, .ipLists = true};
}

class TestDatabase : public QObject {
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> folder;
    std::unique_ptr<Database> here;
    std::unique_ptr<Database> there;

    std::string file(const QString &name) const { return folder->filePath(name).toStdString(); }

private slots:
    void init() {
        folder = std::make_unique<QTemporaryDir>();
        here = std::make_unique<Database>(file("here.db"));
        fill(*here, "here", 10);
        there = std::make_unique<Database>(file("there.db"));
        fill(*there, "there", 40);
    }

    void cleanup() {
        here.reset();
        there.reset();
        folder.reset();
    }

    void values() {
        here->execThrow("CREATE TABLE v (a, b, c, d)");
        here->exec("INSERT INTO v VALUES (?, ?, ?, ?)", 1LL << 40, 1.5, "x", std::string("ы\0я", 5));
        QCOMPARE(text(*here, "SELECT a, b, c, length(CAST(d AS BLOB)), typeof(a), typeof(b) FROM v"), "1099511627776 1.5 x 5 integer real"_L1);
        QCOMPARE(here->exec("UPDATE v SET a = ?", true), 1);
        QCOMPARE(here->exec("UPDATE v SET a = 2 WHERE a = ?", 5), 0);
        QCOMPARE(here->exec("UPDATE nowhere SET a = 1"), -1);
        here->exec("UPDATE v SET a = ?, b = ?, c = ?", u"ю"_s, std::optional<int>(), std::optional<QString>(u"z"_s));
        QCOMPARE(text(*here, "SELECT a, b IS NULL, c FROM v"), u"ю 1 z"_s);
        QVERIFY(here->query("SELECT * FROM nowhere") == nullptr);
        QVERIFY_THROWS_EXCEPTION(std::exception, here->queryThrow("SELECT * FROM nowhere"));
        QVERIFY_THROWS_EXCEPTION(std::exception, here->execThrow("INSERT INTO profiles (id, gid) VALUES (1, 999)")); // no such group
    }

    void transactions() {
        const auto names = [&] { return text(*here, "SELECT name FROM otp_profiles ORDER BY id"); };
        QVERIFY(here->transaction("one", [&] {
            here->execThrow("INSERT INTO otp_profiles VALUES (1, 'one')");
            return true;
        }));
        QCOMPARE(names(), u"one,here"_s);
        QVERIFY(!here->transaction("two", [&] {
            here->execThrow("INSERT INTO otp_profiles VALUES (2, 'two')");
            return false;
        }));
        QVERIFY(!here->transaction("three", [&] {
            here->execThrow("INSERT INTO otp_profiles VALUES (3, 'three')");
            here->execThrow("INSERT INTO otp_profiles VALUES (3, 'three')");
            return true;
        }));
        QVERIFY_THROWS_EXCEPTION(int, here->transaction("four", [&]() -> bool {
            here->execThrow("INSERT INTO otp_profiles VALUES (4, 'four')");
            throw 4;
        }));
        QCOMPARE(names(), u"one,here"_s);
        QVERIFY(here->transaction("again", [] { return true; }));
    }

    void transactionsOfThreads() {
        here->execThrow("CREATE TABLE n (n INTEGER)");
        here->execThrow("INSERT INTO n VALUES (0)");
        const auto count = [&] {
            for (int i = 0; i < 50; ++i) {
                here->transaction("count", [&] {
                    const int n = text(*here, "SELECT n FROM n").toInt();
                    here->execThrow("UPDATE n SET n = ?", n + 1);
                    return true;
                });
            }
        };
        std::thread first(count), second(count);
        first.join();
        second.join();
        QCOMPARE(text(*here, "SELECT n FROM n"), u"100"_s);
    }

    void manyRows() {
        std::vector<std::pair<std::string, std::string>> settings;
        for (int i = 0; i < 4000; ++i) settings.emplace_back("k" + std::to_string(i), std::to_string(i));
        const auto write = [&] {
            here->insertRows("INSERT OR REPLACE INTO settings (key, value)", settings,
                             [](const auto &setting) { return std::tie(setting.first, setting.second); });
        };
        write();
        settings.front().second = "new";
        write();
        QCOMPARE(text(*here, "SELECT COUNT(*), SUM(value) FROM settings WHERE key LIKE 'k%'"), u"4000 7998000.0"_s);
        QCOMPARE(setting(*here, "k0"), u"new"_s);
        settings.clear();
        write();

        QList<int> ids;
        for (int i = 1; i <= 9900; ++i) ids << i;
        here->execThrow("CREATE TABLE many (id INTEGER)");
        here->insertRows("INSERT INTO many", ids, [](int id) { return std::tuple(id); });
        here->execThrow("INSERT INTO many VALUES (20001), (20002)");
        QList<int> found;
        here->readByIds("SELECT id FROM many WHERE id IN", ids, [&](SQLite::Statement &row) { found << row.getColumn(0).getInt(); });
        std::ranges::sort(found);
        QCOMPARE(found, ids);
        here->readByIds("SELECT id FROM many WHERE id IN", {}, [](SQLite::Statement &) { QFAIL("nothing was asked for"); });

        here->deleteByIds("many", "id", ids);
        QCOMPARE(text(*here, "SELECT id FROM many ORDER BY id"), u"20001,20002"_s);
        here->deleteByIds("many", "id", {});
        QCOMPARE(text(*here, "SELECT COUNT(*) FROM many"), u"2"_s);
        QVERIFY_THROWS_EXCEPTION(std::exception, here->deleteByIds("nowhere", "id", {1}));
        QVERIFY_THROWS_EXCEPTION(std::exception, here->readByIds("SELECT id FROM nowhere WHERE id IN", {1}, [](SQLite::Statement &) {}));
    }

    void tables() {
        const auto make = [&](std::initializer_list<Column> columns) { return here->ensureTable("made", columns, "UNIQUE(name)"); };
        QVERIFY(make({{"id", "INTEGER PRIMARY KEY"}, {"name", "TEXT"}}).empty());
        here->execThrow("INSERT INTO made (name) VALUES ('old')");
        QVERIFY(make({{"id", "INTEGER PRIMARY KEY"}, {"name", "TEXT"}}).empty());
        const auto added = make({{"id", "INTEGER PRIMARY KEY"}, {"name", "TEXT"}, {"size", "INTEGER NOT NULL DEFAULT 7"}});
        QCOMPARE(added.size(), size_t(1));
        QCOMPARE(added.front(), std::string("size"));
        QCOMPARE(text(*here, "SELECT id, name, size FROM made"), u"1 old 7"_s);
        QCOMPARE(here->exec("INSERT INTO made (name) VALUES ('old')"), -1);
    }

    // A write of one thread waits for the transaction of another: it must not go when that one fails.
    void writeNextToTransaction() {
        std::atomic<bool> inside = false;
        std::thread other;
        QVERIFY(!here->transaction("fails", [&] {
            other = std::thread([&] {
                inside = true;
                here->exec("UPDATE settings SET value = 'kept' WHERE key = 'theme'");
            });
            while (!inside) std::this_thread::yield();
            QTest::qSleep(50);
            return false;
        }));
        other.join();
        QCOMPARE(setting(*here, "theme"), u"kept"_s);
    }

    void errors() {
        int shown = 0;
        SetNoticeSink([&](const Notice &notice) { shown += notice.text.contains("no_table"_L1); });
        for (int i = 0; i < 5; ++i) here->exec("DELETE FROM no_table");
        QCoreApplication::processEvents();
        QCOMPARE(shown, 1); // the same trouble is not shown again and again
        here->exec("DELETE FROM no_table WHERE 1");
        QCoreApplication::processEvents();
        QCOMPARE(shown, 2);
        SetNoticeSink({});

        QVERIFY(!IsFatalDbError(DescribeDbError(std::runtime_error("x"))));
        QCOMPARE(DescribeDbError(std::runtime_error("x")).code, -1);
        QFile junk(folder->filePath("junk.db"));
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write(QByteArray(8192, 'j'));
        junk.close();
        bool fatal = false;
        try {
            Database broken(file("junk.db"));
        } catch (const std::exception &e) {
            fatal = IsFatalDbError(DescribeDbError(e));
        }
        QVERIFY(fatal);
    }

    void deniedFiles() {
        const QString path = folder->filePath("denied.db");
        QVERIFY(!DbFilesDenied(path));
        for (const QString &name : {path, path + "-wal"}) {
            QFile file(name);
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        QVERIFY(!DbFilesDenied(path));
        QFile::setPermissions(path + "-wal", QFile::ReadOwner);
        QVERIFY(DbFilesDenied(path));
        QFile::setPermissions(path + "-wal", QFile::ReadOwner | QFile::WriteOwner);
        QVERIFY(!DbFilesDenied(path));
    }

    void maintenance() {
        here->execThrow("CREATE TABLE big (id INTEGER PRIMARY KEY, blob TEXT)");
        here->execThrow("WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i + 1 FROM n WHERE i < 9000) INSERT INTO big SELECT i, hex(zeroblob(500)) FROM n");
        here->execThrow("DELETE FROM big");
        const auto size = [&] { return QFileInfo(folder->filePath("here.db")).size(); };
        here->RunMaintenance();
        QVERIFY2(size() < 1024 * 1024, qPrintable(QString::number(size())));
        QCOMPARE(text(*here, "SELECT COUNT(*) FROM profiles"), u"2"_s);
    }

    void saves() {
        SaveParts(*there, file("all.db"), Everything, {"device_id"});
        {
            Database all(file("all.db"));
            for (const auto *table : {"groups", "groups_order", "profiles", "route_profiles"})
                QCOMPARE(text(all, std::string("SELECT COUNT(*) FROM ") + table), u"2"_s);
            QCOMPARE(text(all, "SELECT COUNT(*) FROM route_rules"), u"6"_s);
            QCOMPARE(setting(all, "theme"), u"there"_s);
            QCOMPARE(setting(all, "device_id"), QString());
        }
        QFile saved(folder->filePath("all.db"));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        const auto bytes = saved.readAll();
        QVERIFY(bytes.contains("there") && !bytes.contains("there-device")); // not even in a page that is free now
        QCOMPARE(setting(*there, "device_id"), u"there-device"_s);
    }

    void savesOnePart_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QStringList>("tables");
        QTest::newRow("profiles") << "profiles" << QStringList{"profiles", "groups_order", "groups"};
        QTest::newRow("routes") << "routes" << QStringList{"route_rules", "route_profiles"};
        QTest::newRow("settings") << "settings" << QStringList{"settings", "markers"};
        QTest::newRow("otp") << "otp" << QStringList{"otp_profiles"};
        QTest::newRow("ipLists") << "ipLists" << QStringList{"ip_list_entries", "ip_scans", "ip_lists"};
    }

    void savesOnePart() {
        QFETCH(QString, name);
        QFETCH(QStringList, tables);
        BackupParts parts;
        (name == u"profiles" ? parts.profiles : name == u"routes" ? parts.routes : name == u"settings" ? parts.settings
                               : name == u"otp"                   ? parts.otp : parts.ipLists) = true;
        SaveParts(*there, file("part.db"), parts);
        {
            Database part(file("part.db"));
            for (const auto *table : {"profiles", "groups_order", "groups", "route_rules", "route_profiles", "settings", "markers", "otp_profiles",
                                      "ip_list_entries", "ip_scans", "ip_lists"})
                QVERIFY2((text(part, std::string("SELECT COUNT(*) FROM ") + table) != u"0") == tables.contains(QLatin1StringView(table)), table);
            QCOMPARE(text(part, "SELECT COUNT(*) FROM entity_ids"), u"1"_s);
        }

        // Only this part comes back; the rest stays what it was.
        QCOMPARE(RestoreParts(*here, file("part.db"), parts), 0);
        for (const auto &[table, column] : {std::pair{"profiles", "name"}, {"groups", "name"}, {"route_profiles", "name"}, {"otp_profiles", "name"},
                                            {"ip_list_entries", "value"}, {"ip_scans", "name"}, {"ip_lists", "name"}, {"markers", "key"}})
            QCOMPARE(text(*here, std::string("SELECT DISTINCT ") + column + " FROM " + table),
                     tables.contains(QLatin1StringView(table)) ? u"there"_s : u"here"_s);
        QCOMPARE(setting(*here, "theme"), name == u"settings" ? u"there"_s : u"here"_s);
    }

    void restores() {
        SaveParts(*there, file("all.db"), Everything);
        QCOMPARE(RestoreParts(*here, file("all.db"), Everything, {"device_id"}), 0);
        QCOMPARE(text(*here, "SELECT id, name, gid FROM profiles ORDER BY id"), u"40 there 40,41 there 41"_s);
        QCOMPARE(text(*here, "SELECT name FROM route_rules WHERE route_profile_id = 41 ORDER BY rule_order"), u"there0,there1,there2"_s);
        QCOMPARE(text(*here, "SELECT DISTINCT route_id FROM groups"), u"40"_s);
        QCOMPARE(text(*here, "SELECT DISTINCT source_gid FROM route_profiles"), u"40"_s);
        // The last one is of earlier versions and is not counted any more.
        QCOMPARE(text(*here, "SELECT * FROM entity_ids"), u"45 45 45 45 45 15"_s);
        QCOMPARE(setting(*here, "device_id"), u"here-device"_s);
        QCOMPARE(setting(*here, "remember_id"), u"41"_s);
        QCOMPARE(setting(*here, "current_group"), u"41"_s);
        QCOMPARE(setting(*here, "current_route_id"), u"41"_s);
        // It is an ordinary database again.
        QVERIFY_THROWS_EXCEPTION(std::exception, here->execThrow("INSERT INTO profiles (id, gid) VALUES (1, 999)"));
        QCOMPARE(text(*here, "SELECT COUNT(*) FROM pragma_database_list"), u"1"_s);
    }

    // What the settings name must be there, and it must be what they meant.
    void namesAfterRestoring() {
        SaveParts(*there, file("all.db"), Everything);
        RestoreParts(*here, file("all.db"), {.profiles = true});
        QCOMPARE(setting(*here, "remember_id"), QString::number(-1919));
        QCOMPARE(setting(*here, "current_group"), u"41"_s); // the first one shown
        QCOMPARE(setting(*here, "current_route_id"), u"11"_s);
        QCOMPARE(text(*here, "SELECT DISTINCT route_id FROM groups"), u"-1"_s);
        QCOMPARE(text(*here, "SELECT DISTINCT source_gid FROM route_profiles"), u"-1"_s);
        QCOMPARE(text(*here, "SELECT profile_last_id, group_last_id, otp_profile_last_id FROM entity_ids"), u"45 45 15"_s);
    }

    void routesAlone() {
        SaveParts(*there, file("all.db"), Everything);
        RestoreParts(*here, file("all.db"), {.routes = true});
        QCOMPARE(setting(*here, "remember_id"), u"11"_s);
        QCOMPARE(setting(*here, "current_group"), u"11"_s);
        QCOMPARE(setting(*here, "current_route_id"), u"40"_s);
        QCOMPARE(text(*here, "SELECT DISTINCT route_id FROM groups"), u"-1"_s);
    }

    void settingsAlone() {
        SaveParts(*there, file("all.db"), Everything);
        RestoreParts(*here, file("all.db"), {.settings = true});
        QCOMPARE(setting(*here, "theme"), u"there"_s);
        QCOMPARE(setting(*here, "remember_id"), u"11"_s);
        QCOMPARE(setting(*here, "current_group"), u"11"_s);
        QCOMPARE(setting(*here, "current_route_id"), u"11"_s);
    }

    void namesOfNothing() {
        there->execThrow("UPDATE settings SET value = '77' WHERE key IN ('remember_id', 'current_route_id')");
        there->execThrow("DELETE FROM settings WHERE key = 'current_group'");
        there->execThrow("DELETE FROM groups_order");
        SaveParts(*there, file("all.db"), Everything);
        RestoreParts(*here, file("all.db"), Everything);
        QCOMPARE(setting(*here, "remember_id"), QString::number(-1919));
        QCOMPARE(setting(*here, "current_group"), u"40"_s);
        QCOMPARE(setting(*here, "current_route_id"), u"40"_s);
    }

    // A backup of another version: some columns are only there, others only here.
    void otherColumns() {
        there->execThrow("ALTER TABLE profiles DROP COLUMN added");
        there->execThrow("ALTER TABLE profiles ADD COLUMN \"od\"\"d\" TEXT DEFAULT 'odd'");
        there->execThrow("ALTER TABLE route_rules ADD COLUMN zone TEXT NOT NULL DEFAULT ''");
        there->execThrow("ALTER TABLE route_rules ADD COLUMN hours TEXT");
        there->execThrow("UPDATE route_rules SET zone = 'z' WHERE route_profile_id = 40 AND rule_order = 1");
        there->execThrow("UPDATE route_rules SET hours = '[]' WHERE route_profile_id = 41");
        there->execThrow("DROP TABLE markers");
        there->execThrow("DROP TABLE ip_scans");
        there->execThrow("ALTER TABLE entity_ids DROP COLUMN ip_scan_last_id");
        SaveParts(*there, file("all.db"), Everything);
        QCOMPARE(RestoreParts(*here, file("all.db"), Everything), 1);
        QCOMPARE(text(*here, "SELECT id, added FROM profiles ORDER BY id"), u"40 new,41 new"_s);
        // A rule without one of its conditions would match more, so it is left out, and the rest close up.
        QCOMPARE(text(*here, "SELECT rule_order, name FROM route_rules WHERE route_profile_id = 40 ORDER BY rule_order"), u"0 there0,1 there2"_s);
        QCOMPARE(text(*here, "SELECT COUNT(*) FROM route_rules WHERE route_profile_id = 41"), u"3"_s);
        QCOMPARE(text(*here, "SELECT COUNT(*) FROM markers"), u"0"_s); // those settings went through no migration
        QCOMPARE(text(*here, "SELECT name FROM ip_scans"), u"here"_s);
        QCOMPARE(text(*here, "SELECT ip_list_last_id, ip_scan_last_id FROM entity_ids"), u"45 15"_s);
    }

    // Only databases of earlier versions have a table for scans.
    void withoutScans() {
        here->execThrow("DROP TABLE ip_scans");
        SaveParts(*there, file("all.db"), Everything);
        QCOMPARE(RestoreParts(*here, file("all.db"), Everything), 0);
        QCOMPARE(text(*here, "SELECT name FROM ip_lists"), u"there"_s);
        SaveParts(*here, file("part.db"), {.routes = true});
        QCOMPARE(text(*here, "SELECT ip_list_last_id FROM entity_ids"), u"45"_s);
    }

    void failedRestore() {
        there->execThrow("DROP TABLE otp_profiles");
        there->execThrow("CREATE TABLE otp_profiles (id TEXT, name TEXT)");
        there->execThrow("INSERT INTO otp_profiles VALUES ('not a number', 'x')");
        SaveParts(*there, file("bad.db"), Everything);
        QVERIFY_THROWS_EXCEPTION(std::exception, RestoreParts(*here, file("bad.db"), Everything));
        QCOMPARE(text(*here, "SELECT DISTINCT name FROM profiles"), u"here"_s);
        QCOMPARE(setting(*here, "theme"), u"here"_s);
        QVERIFY_THROWS_EXCEPTION(std::exception, here->execThrow("INSERT INTO profiles (id, gid) VALUES (1, 999)"));
        there->execThrow("DELETE FROM otp_profiles");
        SaveParts(*there, file("good.db"), Everything);
        QCOMPARE(RestoreParts(*here, file("good.db"), Everything), 0);
        QCOMPARE(text(*here, "SELECT DISTINCT name FROM profiles"), u"there"_s);
    }
};

QTEST_GUILESS_MAIN(TestDatabase)
#include "tst_database.moc"
