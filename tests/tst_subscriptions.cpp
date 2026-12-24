#include "include/subscription/Balancer.h"
// FenOsa · 2026-12-23 · GPL-3.0
// What a subscription's document and headers say, and what an update changes in a group. Whole imports of real formats are
// checked on the program itself (tests/ui).
#include "include/configs/common/Protocols.h"
#include "include/subscription/AppLinks.h"
#include "include/subscription/DocumentText.h"
#include "include/subscription/GroupDiff.h"
#include "include/subscription/ImportReport.h"
#include "include/subscription/JobQueue.h"
#include "include/subscription/ServerNotes.h"
#include "include/subscription/reading/AmneziaExport.h"
#include "include/subscription/reading/Formats.h"
#include "include/subscription/reading/YamlMerge.h"

#include <QtTest>

#include <QJsonDocument>
#include <QMap>

#include <atomic>
#include <stdexcept>

using namespace Qt::StringLiterals;
using namespace Subscription;

// The table of protocols brings all of them along; links are told apart by a few here.
namespace Configs::Protocols {
    const ProtocolInfo *ForLink(std::string_view line) {
        static const ProtocolInfo known{};
        return line.starts_with("vless://") || line.starts_with("ss://") ? &known : nullptr;
    }
}

namespace {
    SavedServer saved(int id, const char *content, const char *identity, const char *name) {
        return {id, content, identity, name, name};
    }

    // Arrivals as the group updater hands them over: a known one keeps its row, the others get new rows from 100 on.
    GroupChanges update(const QList<SavedServer> &group, const QList<SavedServer> &document) {
        GroupDiff diff(group);
        QList<ArrivedServer> arrived;
        int nextRow = 100;
        for (const auto &server : document) {
            const bool known = diff.had(server.content);
            const auto row = diff.arrive(server.content);
            arrived << ArrivedServer{row ? *row : nextRow++, row.has_value(), known && !row, server.identity, server.label, server.name};
        }
        return diff.changes(arrived);
    }

    Configs::SubUserInfo notes(const QMap<QByteArray, QString> &headers, const QByteArray &body = {}) {
        return ServerNotes::read([&](QByteArrayView name) {
            for (auto it = headers.begin(); it != headers.end(); ++it) {
                if (it.key().compare(name, Qt::CaseInsensitive) == 0) return it.value();
            }
            return QString();
        }, body);
    }

    ParseReport report(const QString &source, bool imported, const Validation::Issues &issues) {
        ParseReport result;
        result.source = source;
        result.imported = imported;
        result.issues = issues;
        return result;
    }

    Reading::JsonFormat formatOf(const char *json) { return Reading::FormatOf(QJsonDocument::fromJson(json)); }
}

class TestSubscriptions : public QObject {
    Q_OBJECT

private slots:
    void missingAutoFallback() {
        auto config = QJsonDocument::fromJson(R"({
            "outbounds":[{"protocol":"freedom","tag":"pool-direct"},{"protocol":"vless","tag":"outside"},{"protocol":"vless","tag":"pool-1"}],
            "routing":{"balancers":[{"selector":["pool-"],"strategy":{"type":"leastPing"},"fallbackTag":"lost"},
                                    {"selector":["pool-"],"strategy":{"type":"leastPing"},"fallbackTag":"outside"}]}})").object();
        RepairMissingFallback(config);
        const auto pools = config["routing"].toObject()["balancers"].toArray();
        QCOMPARE(pools.at(0).toObject()["fallbackTag"].toString(), "pool-1");
        QCOMPARE(pools.at(1).toObject()["fallbackTag"].toString(), "outside");
    }

    // --- What changes in a group ---

    void nothingChanged() {
        const QList group{saved(1, "a", "ia", "A"), saved(2, "b", "ib", "B")};
        const auto changes = update(group, group);
        QCOMPARE(changes.order, (QList{1, 2}));
        QVERIFY(changes.updates.isEmpty() && changes.obsolete.isEmpty() && changes.added.isEmpty() && changes.deleted.isEmpty());
    }

    void orderComesFromTheDocument() {
        const auto changes = update({saved(1, "a", "ia", "A"), saved(2, "b", "ib", "B")}, {saved(0, "b", "ib", "B"), saved(0, "a", "ia", "A")});
        QCOMPARE(changes.order, (QList{2, 1}));
        QVERIFY(changes.updated.isEmpty());
    }

    void changedServerKeepsItsRow() {
        // Row 1 got a new name but is the same server; row 2 only shares its name with the arrival.
        const auto changes = update({saved(1, "a", "ia", "A"), saved(2, "b", "ib", "B")}, {saved(0, "a2", "ia", "A new"), saved(0, "b2", "other", "B")});
        QCOMPARE(changes.order, (QList{1, 2}));
        QCOMPARE(changes.updates.size(), 2);
        QCOMPARE(changes.updates[0].savedId, 1);
        QVERIFY(!changes.updates[0].byName);
        QCOMPARE(changes.updates[1].savedId, 2);
        QVERIFY(changes.updates[1].byName);
        QCOMPARE(changes.obsolete, (QList{100, 101}));
        QVERIFY(changes.added.isEmpty() && changes.deleted.isEmpty());
    }

    void goneAndNewServers() {
        const auto changes = update({saved(1, "a", "ia", "A"), saved(2, "b", "ib", "B")}, {saved(0, "a", "ia", "A"), saved(0, "c", "ic", "C")});
        QCOMPARE(changes.order, (QList{1, 100}));
        QCOMPARE(changes.obsolete, QList{2});
        QCOMPARE(changes.added, QStringList{"C"});
        QCOMPARE(changes.deleted, QStringList{"B"});
    }

    void repeatedServersArePairedOneToOne() {
        // Two equal servers were saved; three arrive. The third is new and takes nobody's row.
        const auto a = saved(1, "a", "ia", "A");
        const auto changes = update({a, saved(2, "a", "ia", "A")}, {a, a, a});
        QCOMPARE(changes.order, (QList{1, 2, 100}));
        QVERIFY(changes.obsolete.isEmpty() && changes.updates.isEmpty());
        // One arrives instead: the other goes.
        QCOMPARE(update({a, saved(2, "a", "ia", "A")}, {a}).obsolete, QList{2});
    }

    // --- Reading text ---

    void blanksAndMarks() {
        QCOMPARE(Text::trimmed("\xEF\xBB\xBF \xC2\xA0 text\r\n\xC2\xA0"), std::string_view("text"));
        QCOMPARE(Text::trimmed(" \n"), std::string_view());
        QVERIFY(Text::startsWith("VLESS://x", "vless://"));
        QVERIFY(!Text::startsWith("vl", "vless://"));
    }

    void entriesKeepJsonBlocksWhole() {
        const std::string_view text = "ss://one\n{\n \"a\": \"}\"\n}\r\n\n  ss://two  ";
        QList<QByteArray> found;
        for (Text::Entries entries(text); const auto next = entries.next();) {
            if (const auto entry = Text::trimmed(*next); !entry.empty()) found << Text::copied(entry);
        }
        QCOMPARE(found, (QList<QByteArray>{"ss://one", "{\n \"a\": \"}\"\n}", "ss://two"}));
    }

    void commentsLeaveTheirPlace() {
        const std::string_view text = "{\"url\": \"http://a\", // why\n\"b\": /* x\n */ 1}";
        const auto clean = Text::withoutJsonComments(text);
        QCOMPARE(clean.size(), qsizetype(text.size()));
        QCOMPARE(clean.count('\n'), 2);
        const auto json = QJsonDocument::fromJson(clean).object();
        QCOMPARE(json.value("url").toString(), u"http://a"_s);
        QCOMPARE(json.value("b").toInt(), 1);
    }

    void base64() {
        QCOMPARE(Text::fromBase64("aGk="), QByteArray("hi"));
        QVERIFY(Text::fromBase64("a:b").isEmpty());
        QVERIFY(Text::isUrlSafeBase64("a-_b"));
        const QByteArray line(76, 'A');
        const QByteArray wrapped = line + '\n' + line + '\n' + "AAAA";
        QVERIFY(Text::isWrappedBase64(Text::bytes(wrapped)));
        QVERIFY(!Text::isWrappedBase64("AAAAAAAA\nAAAA\nAAAAAAAA"));
        QCOMPARE(Reading::WithoutBase64(QByteArray("ss://x\nss://y").toBase64()), QByteArray("ss://x\nss://y"));
        QCOMPARE(Reading::WithoutBase64("ss://x"), QByteArray("ss://x"));
    }

    // --- What the server tells ---

    void notesFromHeaders() {
        const auto info = notes({{"subscription-userinfo", "upload=1; download=2; total=10; expire=1790000000"},
                                 {"profile-title", "base64:" + QString::fromLatin1(QByteArray("Мой VPN").toBase64())},
                                 {"profile-update-interval", "12"}});
        QVERIFY(info.valid && info.has_quota);
        QCOMPARE(info.used(), 3);
        QCOMPARE(info.remaining(), 7);
        QCOMPARE(info.title, u"Мой VPN"_s);
        QCOMPARE(info.server_interval, 12);
    }

    void notesFromComments() {
        const QByteArray body = "#profile-title: From the text\n// support-url: https://help.example\n\nss://x\n#announce: too late\n";
        for (const auto &document : {body, body.toBase64()}) {
            const auto info = notes({}, document);
            QCOMPARE(info.title, u"From the text"_s);
            QCOMPARE(info.support_url, u"https://help.example"_s);
            QVERIFY(info.announce.isEmpty());
        }
        QCOMPARE(notes({{"Profile-Title", "Header"}}, body).title, u"Header"_s);
        QVERIFY(!notes({}, "ss://x").valid);
    }

    void updateIntervals_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("hours");
        QTest::newRow("hours") << u"24"_s << 24;
        QTest::newRow("quoted") << u"\"6\""_s << 6;
        QTest::newRow("days") << u"2d"_s << 48;
        QTest::newRow("seconds") << u"7200s"_s << 2;
        QTest::newRow("less than an hour") << u"60s"_s << 1;
        QTest::newRow("too long") << u"999999999"_s << 366 * 24;
        QTest::newRow("zero") << u"0"_s << 0;
        QTest::newRow("negative") << u"-5"_s << 0;
        QTest::newRow("text") << u"daily"_s << 0;
    }

    void updateIntervals() {
        QFETCH(QString, text);
        QTEST(notes({{"profile-update-interval", text}}).server_interval, "hours");
    }

    void nameOfTheFile_data() {
        QTest::addColumn<QString>("header");
        QTest::addColumn<QString>("name");
        QTest::newRow("bare") << u"attachment; filename=My.yaml"_s << u"My"_s;
        QTest::newRow("quoted") << u"attachment; filename=\"a; b.txt\""_s << u"a; b"_s;
        QTest::newRow("encoded wins") << u"attachment; filename=x; filename*=UTF-8''%D0%AF.conf"_s << u"Я"_s;
        QTest::newRow("path") << u"attachment; filename=\"../../etc/list.txt\""_s << u"list"_s;
        QTest::newRow("meaningless") << u"attachment; filename=config.json"_s << QString();
        QTest::newRow("nothing") << u"inline"_s << QString();
    }

    void nameOfTheFile() {
        QFETCH(QString, header);
        QTEST(ServerNotes::fileName(header), "name");
    }

    void addressesStayOutOfTheLog() {
        const auto url = u"https://user:pass@example.com/sub/SECRET?token=1"_s;
        const auto text = ServerNotes::withoutAddresses(u"Cannot open %1, moved to https://other.example/SECRET2 now"_s.arg(url), url);
        QCOMPARE(text, u"Cannot open example.com, moved to other.example now"_s);
    }

    // --- Links of other apps ---

    void appLinks_data() {
        QTest::addColumn<QString>("link");
        QTest::addColumn<QString>("url");
        QTest::addColumn<QString>("name");
        const auto address = u"https://example.com/s?a=1&b=2"_s;
        const auto encoded = QString::fromLatin1(QUrl::toPercentEncoding(address));
        QTest::newRow("happ") << u"happ://add/https://example.com/s"_s << u"https://example.com/s"_s << QString();
        QTest::newRow("clash") << u"clash://install-config?url="_s + encoded + u"&name=My"_s << address << u"My"_s;
        QTest::newRow("sing-box") << u"sing-box://import-remote-profile?url="_s + encoded + u"#Mine"_s << address << u"Mine"_s;
        QTest::newRow("own") << u"fenosa://addsub/"_s + QString::fromLatin1((address + u"#Имя"_s).toUtf8().toBase64()) << address << u"Имя"_s;
    }

    void appLinks() {
        QFETCH(QString, link);
        const auto opened = OpenAppLink(link);
        QCOMPARE(opened.refusal, QString());
        QTEST(opened.url, "url");
        QTEST(opened.name, "name");
    }

    void refusedAppLinks() {
        QVERIFY(!OpenAppLink("happ://crypt3/abc").refusal.isEmpty());
        for (const auto *link : {"clash://install-config?url=file%3A%2F%2F%2Fetc%2Fpasswd", "happ://add/javascript:alert(1)", "clash://install-config"}) {
            const auto opened = OpenAppLink(link);
            QVERIFY2(opened.url.isEmpty() && !opened.refusal.isEmpty(), link);
        }
        for (const auto *text : {"https://example.com/add", "vless://add@example.com:443", "ss://add", "plain text", "app://open/x", ""}) {
            QVERIFY2(OpenAppLink(text).isNone(), text);
        }
    }

    void schemes() {
        QCOMPARE(SchemeOf("vless://x"), std::string_view("vless"));
        QVERIFY(SchemeOf("#profile-web-page-url: https://x").empty());
        QVERIFY(SchemeOf("://x").empty());
        QVERIFY(IsRoutingLink("happ://routing/add/e30="));
        QVERIFY(!IsRoutingLink("happ://add/routing/"));
    }

    // --- Formats ---

    void jsonFormats() {
        using enum Reading::JsonFormat;
        QCOMPARE(formatOf(R"({"outbounds": [{"protocol": "vless"}]})"), XrayConfig);
        QCOMPARE(formatOf(R"({"outbounds": [{"type": "vless"}]})"), SingBoxConfig);
        QCOMPARE(formatOf(R"({"type": "vless", "server": "a"})"), SingBoxOutbound);
        QCOMPARE(formatOf(R"({"version": 1, "servers": []})"), Sip008);
        QCOMPARE(formatOf(R"({"proxies": [{"name": "version servers"}]})"), Clash);
        QCOMPARE(formatOf(R"({"a": 1})"), Unknown);
    }

    void textFormats() {
        using enum Reading::TextFormat;
        QCOMPARE(Reading::FormatOf("proxies:\n  - {name: a}\n"), Clash);
        QCOMPARE(Reading::FormatOf("[Interface]\nPrivateKey = x\n[Peer]\nPublicKey = y\n"), WireGuard);
        QCOMPARE(Reading::FormatOf("client\ndev tun\nremote example.com 1194\n"), OpenVpn);
        QCOMPARE(Reading::FormatOf("ss://x\nss://y\n"), Links);
    }

    void amneziaLink() {
        const QByteArray config = "[Interface]\nPrivateKey = x\n[Peer]\nPublicKey = y\n";
        QVERIFY(!Reading::OpenAmneziaLink("vpn://!!!").problem.isEmpty());
        const auto opened = Reading::OpenAmneziaLink("vpn://" + QString::fromLatin1(config.toBase64(QByteArray::Base64UrlEncoding)));
        QCOMPARE(opened.problem, QString());
        QCOMPARE(opened.configs.size(), 1);
        QCOMPARE(opened.configs[0].text.trimmed(), config.trimmed());
    }

    void yamlTemplates() {
        const std::string text = "base: &base {type: ss, port: 1}\nproxies:\n  - {<<: *base, name: a, port: 2}\n  - {name: b}\n";
        const auto document = fkyaml::node::deserialize(text);
        Reading::YamlMerge merge(text);
        const auto *proxies = merge.valueOf(document, "proxies");
        QVERIFY(proxies != nullptr);
        const auto entry = merge.resolved((*proxies)[0]);
        QVERIFY(entry.has_value());
        QCOMPARE((*entry)["type"].as_str(), std::string("ss"));
        QCOMPARE((*entry)["port"].as_int(), 2);
        QVERIFY(!merge.resolved((*proxies)[1]).has_value());
        QVERIFY(merge.valueOf(document, "rules") == nullptr);
    }

    void yamlBombIsRefused() {
        std::string text = "a0: &a0 {k: 1}\n";
        for (int i = 1; i < 30; ++i) {
            const auto previous = "*a" + std::to_string(i - 1);
            text += "a" + std::to_string(i) + ": &a" + std::to_string(i) + " {x: {<<: " + previous + "}, y: " + previous + ", z: " + previous + "}\n";
        }
        text += "proxies: [{<<: *a29, name: a}]\n";
        const auto document = fkyaml::node::deserialize(text);
        Reading::YamlMerge merge(text);
        QElapsedTimer clock;
        clock.start();
        QVERIFY_THROWS_EXCEPTION(Reading::YamlMerge::TooMuch, merge.resolved((*merge.valueOf(document, "proxies"))[0]));
        QVERIFY(clock.elapsed() < 10000);
    }

    // --- The report ---

    void reportJoinsEqualRemarks() {
        using enum Validation::Severity;
        ImportReport all;
        for (int i = 0; i < 20; ++i) all.add(report(u"server %1"_s.arg(i), true, {{Warning, "alpn", "Odd.", "h9"}}));
        all.add(report("broken", false, {{Error, "port", "Bad port.", "0"}}));
        all.add(report("fine", true, {}));
        all.setImported(21);
        QCOMPARE(all.failed(), 1);
        QCOMPARE(all.warned(), 20);
        QVERIFY(all.hasErrors() && all.hasProblems());
        const auto lines = all.lines();
        QCOMPARE(lines.size(), 2);
        QCOMPARE(lines[0].field, u"port"_s);
        QCOMPARE(lines[1].count, 20);
        QVERIFY(lines[1].examples.size() < 20);
        QVERIFY(!ImportReport().hasProblems());
    }

    // --- Jobs ---

    void jobsRunInTurn() {
        JobQueue queue;
        QMutex mutex;
        QStringList done;
        std::atomic running = 0;
        std::atomic overlapped = false;
        const auto step = [&](const QString &name) {
            return [&, name] {
                if (++running > 1) overlapped = true;
                QThread::msleep(2);
                QMutexLocker locker(&mutex);
                done << name;
                --running;
            };
        };
        queue.add({step("a1"), [] { throw std::runtime_error("broken step"); }, step("a2")});
        queue.add({step("b1"), {}, step("b2")});
        QTRY_VERIFY(queue.idle());
        QCOMPARE(done, (QStringList{"a1", "a2", "b1", "b2"}));
        QVERIFY(!overlapped);
        queue.add({step("c")});
        QTRY_VERIFY(queue.idle());
        QCOMPARE(done.last(), u"c"_s);
    }
};

QTEST_GUILESS_MAIN(TestSubscriptions)
#include "tst_subscriptions.moc"
