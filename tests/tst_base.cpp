#include "include/ui/fenosa/Release.h"
// FenOsa · 2026-12-22 · GPL-3.0
#include <QtTest>

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonObject>
#include <QTcpServer>
#include <QUrlQuery>

#include <atomic>
#include <mutex>

#include "include/base/LogBuffer.h"
#include "include/base/Base.h"

using namespace Qt::StringLiterals;

class TestBase : public QObject {
    Q_OBJECT

private slots:
    void officialUpdatesOnly() {
        const auto asset = u"Feno-linux-amd64.zip"_s;
        const auto place = u"https://github.com/fenixosa67/Feno-VPN-client/releases"_s;
        const QByteArray sum(64, 'a');
        const auto sums = QByteArray(64, 'b') + "  Feno-other.zip\n" + sum + "  " + asset.toLatin1() + "\n";
        const auto found = Fenosa::newerRelease(u"v0.10.0"_s, sums, u"0.9.9"_s, asset, place);
        QCOMPARE(found.version, "0.10.0");
        QCOMPARE(found.url, place + u"/download/v0.10.0/"_s + asset);
        QCOMPARE(found.sha256, sum);
        const auto none = [&](const QString &tag, const QByteArray &list, const QString &current, const QString &name) {
            return Fenosa::newerRelease(tag, list, current, name, place).version.isEmpty();
        };
        QVERIFY(none(u"v0.10.0"_s, sums, u"0.10.0"_s, asset));
        QVERIFY(none(u"v0.10.0"_s, sums, u"0.11.0"_s, asset));
        QVERIFY(none(u"v0.10.0"_s, sums, u"0.9.9"_s, u"missing.zip"_s));
        QVERIFY(none(u"v0.10.0"_s, "<html>", u"0.9.9"_s, asset));
        QVERIFY(none(u"v0.10.0-beta"_s, sums, u"0.9.9"_s, asset));
        QVERIFY(none(QString(), sums, u"0.9.9"_s, asset));

        QCOMPARE(Fenosa::tagIn(QUrl(place + u"/download/v1.2.3/SHA256SUMS"_s), place), "v1.2.3");
        QCOMPARE(Fenosa::tagIn(QUrl(u"https://example.org/releases/download/v1.2.3/SHA256SUMS"_s), place), QString());
        QCOMPARE(Fenosa::tagIn(QUrl(place + u"/latest"_s), place), QString());
        // The repository has another name now: GitHub leads to it first, and only then to the release.
        const auto renamed = u"https://github.com/fenixosa67/Another/releases"_s;
        QCOMPARE(Fenosa::tagIn(QUrl(renamed + u"/latest/download/SHA256SUMS"_s), place), QString());
        QCOMPARE(Fenosa::tagIn(QUrl(renamed + u"/download/v1.2.3/SHA256SUMS"_s), place), "v1.2.3");
        QCOMPARE(Fenosa::tagIn(QUrl(u"http://github.com/fenixosa67/Another/releases/download/v1.2.3/SHA256SUMS"_s), place), QString());
    }

    // --- text ---
    void cutsAroundTheFirstMatch() {
        QCOMPARE(SubStrBefore(u"a#b#c"_s, u"#"_s), u"a"_s);
        QCOMPARE(SubStrAfter(u"a#b#c"_s, u"#"_s), u"b#c"_s);
        QCOMPARE(SubStrAfter(u"a://b"_s, u"://"_s), u"b"_s);
        QCOMPARE(SubStrBefore(u"abc"_s, u"#"_s), u"abc"_s);
        QCOMPARE(SubStrAfter(u"abc"_s, u"#"_s), u"abc"_s);
        QCOMPARE(SubStrAfter(u"abc#"_s, u"#"_s), QString());
    }

    void splits() {
        QCOMPARE(SplitLines(u"a\r\n\nb\rc\n"_s), (QStringList{u"a"_s, u"b"_s, u"c"_s}));
        QCOMPARE(SplitLines(QString()), QStringList());
        QCOMPARE(SplitAndTrim(u" a , ,b "_s, u","_s), (QStringList{u"a"_s, QString(), u"b"_s}));
        QCOMPARE(SplitAndTrim(u" a , ,b "_s, u","_s, false), (QStringList{u"a"_s, u"b"_s}));
        QCOMPARE(SplitAndTrim(QString(), u","_s), QStringList{QString()});
        QCOMPARE(SplitAndTrim(QString(), u","_s, false), QStringList());
    }

    void decodesOnlyValidBase64() {
        QCOMPARE(DecodeB64IfValid(u"aGVsbG8="_s), "hello"_ba);
        QCOMPARE(DecodeB64IfValid(u"aGVsbG8"_s), "hello"_ba);
        QCOMPARE(DecodeB64IfValid(u"aGVs bG8="_s), QByteArray());
        QCOMPARE(DecodeB64IfValid(u"vless://x"_s), QByteArray());
        QCOMPARE(DecodeB64IfValid(u"_-8"_s), QByteArray());
        QCOMPARE(DecodeB64IfValid(u"_-8"_s, QByteArray::Base64UrlEncoding), "\xff\xef"_ba);
    }

    void queryValueFallsBack() {
        const QUrlQuery query(u"a=1%202&b=&c=x"_s);
        QCOMPARE(GetQueryValue(query, u"a"_s, u"def"_s), u"1 2"_s);
        QCOMPARE(GetQueryValue(query, u"b"_s, u"def"_s), u"def"_s);
        QCOMPARE(GetQueryValue(query, u"z"_s), QString());
    }

    void randomStringsDiffer() {
        const auto one = GetRandomString(32);
        QCOMPARE(one.size(), 32);
        QVERIFY(QRegularExpression(u"^[A-Za-z0-9]{32}$"_s).match(one).hasMatch());
        QVERIFY(one != GetRandomString(32));
        QCOMPARE(GetRandomString(0), QString());
    }

    void sizes() {
        QCOMPARE(ReadableSize(0), u"0.00 B"_s);
        QCOMPARE(ReadableSize(1023), u"1023.00 B"_s);
        QCOMPARE(ReadableSize(1024), u"1.00 KiB"_s);
        QCOMPARE(ReadableSize(1536LL * 1024 * 1024), u"1.50 GiB"_s);
        QCOMPARE(ReadableSize(std::numeric_limits<qint64>::max()), u"8.00 EiB"_s);
        QCOMPARE(ReadableSize(-5), u"-5.00 B"_s);
    }

    void quota_data() {
        QTest::addColumn<qint64>("bytes");
        QTest::addColumn<QString>("text");
        QTest::newRow("negative") << qint64(-1) << u"0 B"_s;
        QTest::newRow("bytes") << qint64(1023) << u"1023 B"_s;
        QTest::newRow("round") << qint64(5) * 1024 * 1024 * 1024 << u"5 GB"_s;
        QTest::newRow("two places") << qint64(3457448673) << u"3.22 GB"_s;
        QTest::newRow("one place") << qint64(41062) << u"40.1 KB"_s;
        QTest::newRow("no places") << qint64(512) * 1024 << u"512 KB"_s;
        QTest::newRow("rounds up to the next unit") << qint64(1024) * 1024 - 1 << u"1 MB"_s;
    }

    void quota() {
        QFETCH(qint64, bytes);
        QFETCH(QString, text);
        QCOMPARE(QuotaSize(bytes), text);
    }

    void quotaUsage() {
        constexpr qint64 gb = 1024LL * 1024 * 1024;
        QCOMPARE(QuotaUsage(3457448673, 5 * gb), u"3.22 / 5 GB"_s);
        QCOMPARE(QuotaUsage(41062, 50 * gb), u"40.1 KB / 50 GB"_s);
        QCOMPARE(QuotaUsage(3457448673, 0), u"3.22 GB / ∞"_s);
    }

    void shortNamesKeepWholeCharacters() {
        QCOMPARE(ShortDisplayName(u"Germany"_s), u"Germany"_s);
        QCOMPARE(ShortDisplayName(u"Frankfurt am Main"_s, 10), u"Frankfurt…"_s);
        QCOMPARE(ShortDisplayName(u"🇩🇪🇳🇱🇫🇮"_s, 3), u"🇩🇪🇳🇱🇫🇮"_s);
        QCOMPARE(ShortDisplayName(u"🇩🇪🇳🇱🇫🇮🇸🇪"_s, 3), u"🇩🇪🇳🇱…"_s);
    }

    void addresses() {
        QVERIFY(IsIpAddress(u"1.2.3.4"_s));
        QVERIFY(IsIpAddress(u"::1"_s));
        QVERIFY(IsIpAddress(u"[2001:db8::1]"_s));
        QVERIFY(!IsIpAddress(u"example.com"_s));
        QVERIFY(!IsIpAddress(QString()));
        QCOMPARE(DisplayAddress(u"example.com"_s, 443), u"example.com:443"_s);
        QCOMPARE(DisplayAddress(u"2001:db8::1"_s, 443), u"[2001:db8::1]:443"_s);
        QCOMPARE(DisplayAddress(u"[2001:db8::1]"_s, 443), u"[2001:db8::1]:443"_s);
        QCOMPARE(DisplayAddress(QString(), 0), QString());
        QCOMPARE(DisplayAddress(QString(), 80), u":80"_s);
        QCOMPARE(DisplayDest(u"1.2.3.4:443"_s, u"a.b"_s), u"1.2.3.4:443 (a.b)"_s);
        QCOMPARE(DisplayDest(u"a.b:443"_s, u"a.b"_s), u"a.b:443"_s);
        QCOMPARE(DisplayDest(u"1.2.3.4:443"_s, QString()), u"1.2.3.4:443"_s);
        QString host = u"[::1]"_s;
        QCOMPARE(UnwrapIPV6Host(host), u"::1"_s);
        QVERIFY(IsValidPort(1) && IsValidPort(65535) && !IsValidPort(0) && !IsValidPort(65536) && !IsValidPort(-1));
    }

    void portsAreFreeAndDifferent() {
        const int one = MkPort(u"127.0.0.1"_s);
        QVERIFY(IsValidPort(one));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, static_cast<quint16>(one)));
        const auto many = MkManyPorts(20, u"127.0.0.1"_s);
        QCOMPARE(many.size(), 20);
        QCOMPARE(QSet<int>(many.cbegin(), many.cend()).size(), 20);
        QVERIFY(!many.contains(0));
        QCOMPARE(MkManyPorts(0), QList<int>());
    }

    // --- JSON ---
    void json() {
        QCOMPARE(QString2QJsonObject(u"{\"a\":1}"_s), (QJsonObject{{u"a"_s, 1}}));
        QCOMPARE(QString2QJsonObject(u"[1]"_s), QJsonObject());
        QCOMPARE(QString2QJsonObject(u"{broken"_s), QJsonObject());
        QCOMPARE(QJsonObject2QString({{u"a"_s, 1}}, true), u"{\"a\":1}"_s);
        QCOMPARE(QJsonObject2QString({{u"a"_s, 1}}, false), u"{\n    \"a\": 1\n}\n"_s);
        QCOMPARE(QListStr2QJsonArray({u"a"_s, u"  "_s, QString(), u" b "_s}), (QJsonArray{u"a"_s, u" b "_s}));
        QCOMPARE(QListInt2QJsonArray({3, 0, -1}), (QJsonArray{3, 0, -1}));
        QCOMPARE(QJsonArray2QListInt({3, u"x"_s, -1}), (QList<int>{3, 0, -1}));
        QCOMPARE(QJsonArray2QListString({u"a"_s, 5, u""_s}), (QStringList{u"a"_s, QString(), u""_s}));
        QCOMPARE(QListInt2QListString({3, -1}), (QStringList{u"3"_s, u"-1"_s}));
        QCOMPARE(QStringList2QListInt({u"3"_s, u"x"_s, u"-1"_s}), (QList<int>{3, 0, -1}));
    }

    void files() {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"f"_s);
        QFile file(path);
        QVERIFY(file.open(QFile::WriteOnly));
        file.write("a\r\n\xd0\xb1");
        file.close();
        QCOMPARE(ReadFile(path), "a\r\n\xd0\xb1"_ba);
        QCOMPARE(ReadFileText(path), u"a\nб"_s);
        QCOMPARE(ReadFile(dir.filePath(u"none"_s)), QByteArray());
        QCOMPARE(ReadFileText(dir.filePath(u"none"_s)), QString());
    }

    // --- the user's log ---
    void hidesSecrets_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("shown");
        QTest::newRow("plain") << u"started"_s << u"started"_s;
        QTest::newRow("subscription") << u"get https://u:p@host.example/sub/SECRET?t=1 ok"_s << u"get https://host.example/… ok"_s;
        QTest::newRow("bare host") << u"https://host.example/"_s << u"https://host.example/"_s;
        QTest::newRow("public file") << u"https://github.com/a/b.srs"_s << u"https://github.com/a/b.srs"_s;
        QTest::newRow("share link") << u"bad vless://id@host:1?x#y"_s << u"bad vless://…"_s;
        QTest::newRow("dns address") << u"tls://1.1.1.1"_s << u"tls://1.1.1.1"_s;
        QTest::newRow("uuid") << u"id 12345678-1234-1234-1234-123456789abc!"_s << u"id 1234…!"_s;
        QTest::newRow("mac") << u"router mac aa:bb:cc:dd:ee:ff"_s << u"router mac aa:…"_s;
    }

    void hidesSecrets() {
        QFETCH(QString, text);
        QFETCH(QString, shown);
        QCOMPARE(WithoutSecrets(text), shown);
    }

    void logGoesToTheSinkAndTheBuffer() {
        QStringList seen;
        SetUserLogSink([&](const QString &line) { seen << line; });
        const auto before = Logging::BufferedNewestSeq();
        LogForUser(u"one\ntwo vless://secret"_s);
        SetUserLogSink([](const QString &) { throw 1; });
        LogForUser(u"three"_s); // a throwing sink must not get out
        SetUserLogSink(nullptr);
        QCOMPARE(seen, QStringList{u"one\ntwo vless://…"_s});
        const auto held = Logging::BufferedLinesAfter(before, 10);
        QCOMPARE(held.lines.size(), 3);
        QCOMPARE(held.lines.at(1).text, u"two vless://…"_s);
        QCOMPARE(held.newestSeq, before + 3);
        QVERIFY(!held.more);
        QVERIFY(Logging::BufferedLinesAfter(before, 2).more);
        QCOMPARE(Logging::BufferedTail(1).lines.constFirst().text, u"three"_s);
        QCOMPARE(Logging::BufferedLinesAfter(before + 3, 10).lines.size(), 0);
    }

    void logBufferIsBounded() {
        const auto before = Logging::BufferedNewestSeq();
        for (int i = 0; i < 5100; ++i) Logging::BufferUserLog(QString::number(i));
        auto held = Logging::BufferedTail(100000);
        QCOMPARE(held.lines.size(), 5000);
        QCOMPARE(held.newestSeq, before + 5100);
        QCOMPARE(held.oldestSeq, held.lines.constFirst().seq);
        QCOMPARE(Logging::BufferedLinesAfter(0, 1).lines.constFirst().seq, held.oldestSeq);
        Logging::BufferUserLog(QString(9000, u'x') + u"\r\n\r\n"_s);
        held = Logging::BufferedTail(1);
        QCOMPARE(held.lines.constFirst().text.size(), 8192);
        QVERIFY(held.lines.constFirst().text.endsWith(u'…'));
        for (int i = 0; i < 600; ++i) Logging::BufferUserLog(QString(8000, u'y'));
        QVERIFY(Logging::BufferedTail(100000).lines.size() <= 4 * 1024 * 1024 / 16000);
    }

    void dialogMessages() {
        QList<QPair<WindowRequest, QStringList>> seen;
        AskWindow(WindowRequest::Raise, {}); // nobody listens: dropped
        SetWindowRequestSink([&](WindowRequest message, const QStringList &args) { seen.append({message, args}); });
        AskWindow(WindowRequest::RestartProgram, {u"x"_s});
        SetWindowRequestSink(nullptr);
        QCOMPARE(seen.size(), 1);
        QCOMPARE(seen.constFirst().first, WindowRequest::RestartProgram);
        QCOMPARE(seen.constFirst().second, QStringList{u"x"_s});
    }

    // --- threads ---
    void newThreadIsAnotherThread() {
        std::atomic<QThread *> where = nullptr;
        std::atomic_bool nested = false;
        runOnNewThread([&] {
            QEventLoop loop; // callers wait for network answers this way
            QTimer::singleShot(1, &loop, &QEventLoop::quit);
            loop.exec();
            nested = true;
            where = QThread::currentThread();
        });
        QTRY_VERIFY(where != nullptr);
        QVERIFY(where != thread());
        QVERIFY(nested);
    }

    void uiThreadRunsAtOnceWhenAlreadyThere() {
        bool ran = false;
        runOnUiThread([&] { ran = true; });
        QVERIFY(ran);
    }

    void uiThreadFromAWorker() {
        std::atomic_bool waited = false, finished = false;
        QThread *seen = nullptr;
        QList<int> order;
        runOnNewThread([&] {
            for (int i = 0; i < 5; ++i) runOnUiThread([&, i] { order << i; });
            runOnUiThread([&] { seen = QThread::currentThread(); }, true);
            waited = seen != nullptr;
            finished = true;
        });
        QTRY_VERIFY(finished);
        QVERIFY(waited);
        QCOMPARE(seen, thread());
        QCOMPARE(order, (QList<int>{0, 1, 2, 3, 4}));
    }

    void namedThreadKeepsTheOrder() {
        QThread worker;
        std::mutex mutex;
        QList<int> order;
        QThread *seen = nullptr;
        // Before the thread runs too: the program queues work for threads it is about to start.
        for (int i = 0; i < 3; ++i) runOnThread([&, i] { std::lock_guard lock(mutex); order << i; }, &worker);
        worker.start();
        for (int i = 3; i < 6; ++i) runOnThread([&, i] { std::lock_guard lock(mutex); order << i; }, &worker);
        bool ticked = false; // the waiting thread keeps handling its own events
        QTimer::singleShot(0, this, [&] { ticked = true; });
        runOnThread([&] { QThread::msleep(50); seen = QThread::currentThread(); }, &worker, true);
        QCOMPARE(seen, &worker);
        QVERIFY(ticked);
        QCOMPARE(order, (QList<int>{0, 1, 2, 3, 4, 5}));
        worker.quit();
        QVERIFY(worker.wait(5000));
    }

    void anObjectsThreadRunsLaterNotNow() {
        QObject here;
        bool ran = false;
        runOnThread([&] { ran = true; }, &here);
        QVERIFY(!ran);
        QTRY_VERIFY(ran);
    }

    void timeouts() {
        QObject owner;
        int fired = 0;
        setTimeout([&] { ++fired; }, &owner, 10);
        auto *gone = new QObject;
        setTimeout([&] { fired += 100; }, gone, 10);
        delete gone;
        QTest::qWait(80);
        QCOMPARE(fired, 1);
    }

    void dialogsAreCountedWithoutAWindow() {
        QVERIFY(!IsGuiApp());
        const int before = HeadlessDialogCount();
        MessageBoxWarning(u"t"_s, u"a\nb"_s);
        MessageBoxInfo(u"t"_s, u"x"_s);
        ShowPassiveWarning(u"t"_s, u"x"_s);
        QCOMPARE(HeadlessDialogCount(), before + 3);
        QVERIFY(!isDarkMode());
    }
};

QTEST_GUILESS_MAIN(TestBase)
#include "tst_base.moc"
