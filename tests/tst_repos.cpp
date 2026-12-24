// FenOsa · 2026-12-23 · GPL-3.0
// What the tables hold: address lists, one-time passwords, traffic, counters. And the order of profiles in a group.
#include "include/base/Notice.h"
#include "include/database/EntityIds.h"
#include "include/database/IpListsRepo.h"
#include "include/database/MarkersRepo.h"
#include "include/database/OtpProfilesRepo.h"
#include "include/database/StatsFile.h"
#include "include/database/TrafficStatsRepo.h"
#include "include/database/entities/Group.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace Configs;
using namespace Qt::StringLiterals;

namespace {
    using Ids = QList<int>;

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

    QString addresses(const QList<IpListEntry> &entries) {
        QStringList list;
        for (const auto &entry : entries) list << (entry.port ? u"%1:%2"_s.arg(entry.cidr).arg(entry.port) : entry.cidr);
        return list.join(u' ');
    }

    struct TestGroup : Group {
        explicit TestGroup(const Ids &members) { profiles = members; }
    };
}

class TestRepos : public QObject {
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> folder;
    std::unique_ptr<Database> db;
    int notices = 0;

    std::string file(const QString &name) const { return folder->filePath(name).toStdString(); }

private slots:
    void initTestCase() {
        SetNoticeSink([this](const Notice &) { ++notices; });
    }

    void init() {
        folder = std::make_unique<QTemporaryDir>();
        db = std::make_unique<Database>(file("test.db"));
        PrepareEntityIds(*db);
        notices = 0;
    }

    // No step may show an error; those that provoke one take it back.
    void cleanup() {
        QCoreApplication::processEvents();
        db.reset();
        folder.reset();
        QCOMPARE(notices, 0);
    }

    void counters() {
        QCOMPARE(TakeIds(*db, "ip_list_last_id").value_or(-1), 1);
        QCOMPARE(TakeIds(*db, "ip_list_last_id", 5).value_or(-1), 2);
        QCOMPARE(TakeIds(*db, "ip_list_last_id").value_or(-1), 7);
        QCOMPARE(TakeIds(*db, "profile_last_id").value_or(-1), 1);
        PrepareEntityIds(*db);
        QCOMPARE(text(*db, "SELECT COUNT(*), ip_list_last_id FROM entity_ids"), u"1 7"_s);
        db->execThrow("DELETE FROM entity_ids");
        QVERIFY(!TakeIds(*db, "ip_list_last_id"));
        QCoreApplication::processEvents();
        QCOMPARE(std::exchange(notices, 0), 1);
    }

    void markers() {
        MarkersRepo repo(*db);
        QVERIFY(!repo.IsMarked("a"));
        repo.Mark("a");
        repo.Mark("a");
        QVERIFY(repo.IsMarked("a") && !repo.IsMarked("b"));
    }

    void oneTimePasswords() {
        OtpProfilesRepo repo(*db);
        const auto first = OtpProfilesRepo::NewOtpProfile(), second = OtpProfilesRepo::NewOtpProfile();
        first->name = u"Имя"_s;
        first->secret = u"AAAA"_s;
        first->type = OTP::Type::HOTP;
        first->counter = 1LL << 40;
        second->name = u"two"_s;
        QVERIFY(!repo.Save(first));
        QVERIFY(repo.AddOtpProfile(first) && repo.AddOtpProfile(second));
        QVERIFY(!repo.AddOtpProfile(first));
        QCOMPARE(repo.GetOtpProfile(first->id), first); // the same object
        first->digits = 8;
        QVERIFY(repo.Save(first));

        OtpProfilesRepo again(*db);
        const auto read = again.GetOtpProfile(first->id);
        QVERIFY(read && read != first);
        QCOMPARE(read->ExportToJson(), first->ExportToJson());
        again.UpdateOtpProfilesOrder({second->id, first->id});
        QCOMPARE(again.GetAllOtpProfiles().value(0)->name, u"two"_s);
        again.Save(read); // keeps its place
        QCOMPARE(again.GetAllOtpProfiles().value(1), read);
        again.DeleteOtpProfile(first->id);
        QVERIFY(!again.GetOtpProfile(first->id));
        QCOMPARE(again.GetAllOtpProfiles().size(), 1);
    }

    // ---- address lists ----

    void lists() {
        IpListsRepo repo(*db);
        db->execThrow("INSERT INTO ip_lists (id, name, role) VALUES (1, 'мой', 0), (2, 'found', 1), (3, 'work', 2), (4, 'odd', 77)");
        db->execThrow("INSERT INTO ip_list_entries (ip_list_id, entry_order, cidr, port, latency_ms, loss_pct) VALUES "
                      "(1, 0, 'c', 0, 9, 0), (1, 1, 'a', 53, 5, 0), (1, 2, '2.2.2.0/24', 0, 0, NULL), "
                      "(2, 0, 'never', 0, 0, NULL), (2, 1, 'slow', 0, 90, 0), (2, 2, 'lossy', 0, 5, 50), (2, 3, 'quick', 0, 10, NULL), (2, 4, 'same', 0, 10, 0)");
        QCOMPARE(repo.GetIpListHeader(1)->name, u"мой"_s);
        QVERIFY(!repo.GetIpListHeader(1)->IsHidden() && !repo.GetIpListHeader(2)->IsHidden());
        QVERIFY(repo.GetIpListHeader(3)->IsHidden() && !repo.GetIpListHeader(4)->IsHidden());
        QVERIFY(!repo.GetIpListHeader(5));
        QCOMPARE(addresses(repo.GetEntries(1)), u"c a:53 2.2.2.0/24"_s);
        QCOMPARE(addresses(repo.GetEntries(1, 2)), u"c a:53"_s);
        QCOMPARE(addresses(repo.GetEntries(1, 0)), QString());
        QCOMPARE(addresses(repo.GetEntries(2)), u"quick same slow lossy never"_s); // what a scan had found: best first
        QCOMPARE(repo.GetBestEntry(1)->cidr, u"c"_s);
        QCOMPARE(repo.GetBestEntry(2)->cidr, u"quick"_s);
        QVERIFY(!repo.GetBestEntry(3) && !repo.GetBestEntry(5));
    }

    void firstVersionOfTheEntries() {
        { IpListsRepo repo(*db); }
        db->execThrow("INSERT INTO ip_lists (id, name) VALUES (4, 'old')");
        db->execThrow("DROP TABLE ip_list_entries");
        db->execThrow("CREATE TABLE ip_list_entries (ip_list_id INTEGER NOT NULL, entry_order INTEGER NOT NULL, cidr TEXT NOT NULL, "
                      "port INTEGER NOT NULL DEFAULT 0, latency_ms INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (ip_list_id, entry_order))");
        db->execThrow("INSERT INTO ip_list_entries VALUES (4, 0, 'x', 53, 7), (4, 1, 'y', 0, 0), (4, 2, 'x', 53, 9)"); // one of them twice
        for (int start = 0; start < 2; ++start) {
            IpListsRepo repo(*db);
            QCOMPARE(addresses(repo.GetEntries(4)), u"x:53 y"_s);
        }
        QCOMPARE(text(*db, "SELECT COUNT(*) FROM sqlite_master WHERE name LIKE '%legacy%'"), u"0"_s);
    }

    // Only the entries of the valid generation count.
    void cutShort() {
        IpListsRepo repo(*db);
        db->execThrow("INSERT INTO ip_lists (id, entries_generation) VALUES (1, 3)");
        db->execThrow("INSERT INTO ip_list_entries (ip_list_id, generation, entry_order, cidr) VALUES (1, 0, 0, 'before'), (1, 3, 0, 'a'), (1, 9, 0, 'after')");
        QCOMPARE(addresses(repo.GetEntries(1)), u"a"_s);
    }

    // ---- statistics ----

    void traffic() {
        TrafficStatsRepo repo(*db);
        repo.UpsertConfigMinuteBatch({{3600, 1, 10, 20}, {3660, 1, 1, 2}, {3660, 2, 100, 200}});
        repo.UpsertConfigMinuteBatch({{3660, 1, 5, 5}});
        repo.UpsertAppMinuteBatch({{3600, u"browser"_s, 1, 2, 30, 40}, {7200, u"idle"_s}});
        db->execThrow("INSERT INTO app_traffic_minute (bucket_start, process_name, up, down) VALUES (3600, 'early', 7, 8)");

        const auto usage = [&](qint64 from, qint64 to) {
            QStringList rows;
            for (const auto &row : repo.QueryConfigUsage(from, to)) rows << u"%1:%2/%3"_s.arg(row.profile_id).arg(row.up).arg(row.down);
            rows.sort();
            return rows.join(u' ');
        };
        const auto apps = [&](AppRoute route) {
            QStringList rows;
            for (const auto &row : repo.QueryAppUsage(0, 10'000, route)) rows << u"%1:%2/%3"_s.arg(row.process_name).arg(row.up).arg(row.down);
            rows.sort();
            return rows.join(u' ');
        };
        const auto series = [&](qint64 step, qint64 offset) {
            QStringList rows;
            for (const auto &point : repo.QueryConfigSeries(0, 10'000, step, offset)) rows << u"%1:%2/%3"_s.arg(point.bucket_start).arg(point.up).arg(point.down);
            return rows.join(u' ');
        };
        for (int pass = 0; pass < 3; ++pass) { // by the minute, by the hour, and once more
            QCOMPARE(usage(0, 10'000), u"1:16/27 2:100/200"_s);
            QCOMPARE(usage(3600, 3600), QString());
            QCOMPARE(apps(AppRoute::All), u"browser:31/42 early:7/8"_s);
            QCOMPARE(apps(AppRoute::Proxy), u"browser:1/2"_s);
            QCOMPARE(apps(AppRoute::Direct), u"browser:30/40"_s);
            QCOMPARE(series(3600, 0), u"3600:116/227"_s);
            QCOMPARE(series(86'400, 7200), u"-7200:116/227"_s);
            repo.RollupMinuteToHour(7200);
        }
        QCOMPARE(series(60, 0), u"3600:116/227"_s);
        QCOMPARE(series(0, 0), QString());
        QCOMPARE(text(*db, "SELECT COUNT(*) FROM config_traffic_minute"), u"0"_s);
        QCOMPARE(text(*db, "SELECT bucket_start FROM app_traffic_minute"), u"7200"_s);
        repo.PruneHour(3601);
        QCOMPARE(usage(0, 10'000), QString());

        repo.UpsertConfigMeta({5, u"name"_s, u"group"_s, u"vless"_s, u"host"_s, 10, 11});
        repo.UpsertConfigMeta({5, u"name 2"_s, u"group"_s, u"vless"_s, u"host"_s, 20, 21});
        const auto meta = repo.GetAllConfigMeta();
        QCOMPARE(meta.size(), 1);
        QCOMPARE(meta[0].name, u"name 2"_s);
        QCOMPARE(meta[0].first_seen, 10);
        QCOMPARE(meta[0].last_seen, 21);
        repo.UpsertAppMeta(u"app"_s, u"C:/a"_s, 1);
        repo.UpsertAppMeta(u"app"_s, u"C:/b"_s, 2);
        QCOMPARE(repo.GetAllAppMeta().value(0).last_path, u"C:/b"_s);
        QCOMPARE(repo.GetAllAppMeta().value(0).first_seen, 1);
    }

    void trafficPauses() {
        TrafficStatsRepo repo(*db);
        db->execThrow("DROP TABLE config_traffic_minute");
        for (int i = 0; i < 4; ++i) repo.UpsertConfigMinuteBatch({{60, 1, 1, 1}});
        QVERIFY(!repo.Disabled());
        repo.UpsertAppMinuteBatch({{60, u"app"_s, 1, 1}}); // this one works, so the count starts again
        for (int i = 0; i < 5; ++i) {
            QVERIFY(!repo.Disabled());
            repo.UpsertConfigMinuteBatch({{60, 1, 1, 1}});
        }
        QVERIFY(repo.Disabled());
        QVERIFY(!QFile::exists(QString::fromStdString(DbRebuildMarkerPath(file("test.db"))))); // the file itself is sound
        QCoreApplication::processEvents();
        QCOMPARE(std::exchange(notices, 0), 2); // the failure and the pause
    }

    void brokenStatsFile() {
        const auto stats = QString::fromStdString(UsableStatsFile(file("test.db")));
        QCOMPARE(stats, folder->filePath("fenosa_stats.db"));
        { Database made(stats.toStdString()); made.execThrow("CREATE TABLE t (a)"); }
        QCOMPARE(QString::fromStdString(UsableStatsFile(file("test.db"))), stats);
        const auto aside = [&] { return QDir(folder->path()).entryList({"fenosa_stats.db.broken-*"}).size(); };
        QCOMPARE(aside(), 0);

        QFile marker(QString::fromStdString(DbRebuildMarkerPath(stats.toStdString())));
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.close();
        UsableStatsFile(file("test.db"));
        QCOMPARE(aside(), 1);
        QVERIFY(!marker.exists() && !QFile::exists(stats));

        QFile junk(stats);
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write(QByteArray(8192, 'j'));
        junk.close();
        QTest::qSleep(1100); // the names tell the seconds
        UsableStatsFile(file("test.db"));
        QCOMPARE(aside(), 2);
    }

    // ---- the order of a group ----

    void members() {
        TestGroup group({1, 2, 3});
        group.AddProfileBatch({3, 4, 1, 5});
        QCOMPARE(group.Profiles(), (Ids{1, 2, 3, 4, 5}));
        QVERIFY(group.PinProfiles({4, 2, 9}));
        QVERIFY(!group.PinProfiles({4}));
        QCOMPARE(group.DisplayedProfiles(), (Ids{2, 4, 1, 3, 5}));
        QCOMPARE(group.Profiles(), (Ids{1, 2, 3, 4, 5}));
        QCOMPARE(group.PinnedCount(), 2);
        group.RemoveProfileBatch({2, 5});
        QCOMPARE(group.DisplayedProfiles(), (Ids{4, 1, 3}));
        QVERIFY(group.HasProfile(3) && !group.HasProfile(2) && !group.IsPinned(2));
        QCOMPARE(group.UnpinProfiles({4, 1}), (Ids{4}));
        QCOMPARE(group.DisplayedProfiles(), (Ids{1, 3, 4}));
    }

    void namedOrders() {
        TestGroup group({1, 2, 3, 4});
        group.custom_order = {3, 9, 1, 3};
        group.pinned = {8, 2, 2};
        QCOMPARE(group.DisplayedProfiles(), (Ids{2, 3, 1, 4}));
        QCOMPARE(group.PinnedCount(), 1);
        QVERIFY(group.NormalizePins());
        QVERIFY(!group.NormalizePins());
        QCOMPARE(group.pinned, (Ids{2}));
        QCOMPARE(group.custom_order, (Ids{3, 1}));
    }

    void moves_data() {
        QTest::addColumn<int>("from");
        QTest::addColumn<int>("target");
        QTest::addColumn<bool>("below");
        QTest::addColumn<int>("row");
        QTest::addColumn<Ids>("shown");
        QTest::addColumn<Ids>("pinned");
        // 1 and 2 are pinned, 3 to 5 are not.
        QTest::newRow("down") << 2 << 4 << true << 4 << Ids{1, 2, 4, 5, 3} << Ids{1, 2};
        QTest::newRow("up") << 4 << 2 << false << 2 << Ids{1, 2, 5, 3, 4} << Ids{1, 2};
        QTest::newRow("to the end") << 2 << 5 << false << 4 << Ids{1, 2, 4, 5, 3} << Ids{1, 2};
        QTest::newRow("nowhere") << 3 << 3 << false << -1 << Ids{1, 2, 3, 4, 5} << Ids{1, 2};
        QTest::newRow("below the one above") << 3 << 2 << true << -1 << Ids{1, 2, 3, 4, 5} << Ids{1, 2};
        QTest::newRow("among the pinned") << 0 << 1 << true << 1 << Ids{2, 1, 3, 4, 5} << Ids{2, 1};
        QTest::newRow("gets pinned") << 4 << 0 << false << 0 << Ids{5, 1, 2, 3, 4} << Ids{5, 1, 2};
        QTest::newRow("gets pinned in place") << 2 << 1 << true << 2 << Ids{1, 2, 3, 4, 5} << Ids{1, 2, 3};
        QTest::newRow("gets loose") << 0 << 3 << false << 2 << Ids{2, 3, 1, 4, 5} << Ids{2};
        QTest::newRow("gets loose in place") << 1 << 2 << false << 1 << Ids{1, 2, 3, 4, 5} << Ids{1};
        QTest::newRow("from outside") << 7 << 0 << false << -1 << Ids{1, 2, 3, 4, 5} << Ids{1, 2};
        QTest::newRow("to outside") << 0 << 6 << false << -1 << Ids{1, 2, 3, 4, 5} << Ids{1, 2};
    }

    void moves() {
        QFETCH(int, from);
        QFETCH(int, target);
        QFETCH(bool, below);
        TestGroup group({1, 2, 3, 4, 5});
        group.pinned = {1, 2};
        QTEST(group.MoveProfile(from, target, below), "row");
        QTEST(group.DisplayedProfiles(), "shown");
        QTEST(group.pinned, "pinned");
        auto all = group.Profiles();
        std::ranges::sort(all);
        QCOMPARE(all, (Ids{1, 2, 3, 4, 5}));
    }

    void sortsAndBack() {
        TestGroup group({3, 1, 2});
        group.SetSort({GroupSortMethod::ByName, true});
        QVERIFY(group.KeepsSorted() && group.SortReads(SortInput::Config) && !group.SortReads(SortInput::Traffic));
        QCOMPARE(group.custom_order, (Ids{3, 1, 2}));
        group.profiles = {1, 2, 3}; // sorted
        group.AddProfileBatch({5, 4});
        group.SetSort({GroupSortMethod::ByLatency});
        QVERIFY(group.SortReads(SortInput::TestResult) && !group.SortReads(SortInput::Config));
        QCOMPARE(group.custom_order, (Ids{3, 1, 2})); // still the one from before the first sort
        group.pinned = {2};
        QCOMPARE(group.DisplayedProfiles(), (Ids{2, 1, 3, 5, 4}));
        group.RestoreOriginalOrder();
        QVERIFY(!group.KeepsSorted());
        QCOMPARE(group.Profiles(), (Ids{3, 1, 2, 4, 5}));
        QCOMPARE(group.DisplayedProfiles(), (Ids{2, 3, 1, 4, 5}));

        // Moving a row by hand ends a sort, with the order that was on the screen.
        group.SetSort({GroupSortMethod::ByName});
        group.profiles = {1, 2, 3, 4, 5};
        QCOMPARE(group.MoveProfile(4, 1, false), 1);
        QVERIFY(!group.KeepsSorted());
        QCOMPARE(group.DisplayedProfiles(), (Ids{2, 5, 1, 3, 4}));
    }

    // ---- subscriptions ----

    void userInfo() {
        auto info = ParseSubUserInfo(u"upload=1; Download = 2;total=10; expire=1700000000"_s);
        QVERIFY(info.valid && info.has_quota && info.isExpired());
        QCOMPARE(info.used(), 3);
        QCOMPARE(info.remaining(), 7);
        QCOMPARE(info.percentUsed(), 30.0);
        QCOMPARE(ParseSubUserInfo(u"expire=4000000000000"_s).expire, 4'000'000'000);
        QVERIFY(!ParseSubUserInfo(u"expire=4000000000"_s).has_quota);
        QVERIFY(!ParseSubUserInfo(u"nothing here"_s).valid);
        QVERIFY(!ParseSubUserInfo({}).valid);
        info.title = u"Имя"_s;
        info.refill = 5;
        info.server_interval = 60;
        QCOMPARE(SubUserInfo::fromJson(info.toJson()).toJson(), info.toJson());
        QCOMPARE(info.toJson().size(), 9);
        QVERIFY(SubUserInfo().toJson().isEmpty());
        info.download = 100;
        QCOMPARE(info.remaining(), 0);
        QCOMPARE(info.percentUsed(), 100.0);
    }

    void subscriptionOptions() {
        QVERIFY(SubscriptionOptions().ToJson().isEmpty());
        const auto json = QJsonDocument::fromJson(R"({"user_agent":"a","hwid":"b","hwid_os":"c","hwid_os_version":"d","hwid_model":"e",
            "tls_version":2,"http_version":0,"send_hwid":1,"update_interval":30,"respect_server_interval":false,"refresh_on_start":true,
            "ping_on_start":true,"name_filter":"f","name_exclude":"g","type_exclude":["vmess","ss"],"country_filter":"!RU","keep_working":true,
            "remove_duplicates":true,"remove_insecure":true,"remove_invalid":true,"url_test":true,"remove_unavailable":true,
            "sort_by_latency":true,"hide_card":true})").object();
        QCOMPARE(json.size(), 24);
        const auto options = SubscriptionOptions::FromJson(json);
        QCOMPARE(options.ToJson(), json);
        QVERIFY(options.SameFilters(options) && !options.SameFilters({}));
        auto other = options;
        other.type_exclude = {"ss", "vmess"};
        other.user_agent = "z";
        QVERIFY(options.SameFilters(other));

        const auto odd = SubscriptionOptions::FromJson({{"tls_version", 9}, {"http_version", "x"}, {"send_hwid", 7}, {"update_interval", -5},
                                                        {"type_exclude", QJsonArray{"juicity", " ss ", "ss", ""}}});
        QCOMPARE(odd.ToJson(), (QJsonObject{{"type_exclude", QJsonArray{"ss"}}}));
    }
};

QTEST_GUILESS_MAIN(TestRepos)
#include "tst_repos.moc"
