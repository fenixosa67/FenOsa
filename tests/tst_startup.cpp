// FenOsa · 2026-12-22 · GPL-3.0
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>
#include <QUuid>

#include <atomic>
#include <thread>

#include "include/startup/CommandLine.h"
#include "include/startup/InstanceChannel.h"
#include "include/startup/Languages.h"

using namespace Fenosa;

namespace {
    QString uniqueName() {
        return "fenosa-test-" + QUuid::createUuid().toString(QUuid::Id128);
    }

    // Another copy of the program: it writes from a thread of its own, as it would from its own process.
    class Copy {
    public:
        Copy(const QString &name, const QStringList &lines) : m_thread([this, name, lines] { sent = InstanceChannel::send(name, lines); }) {}
        ~Copy() { m_thread.join(); }
        std::atomic<bool> sent = false;

    private:
        std::thread m_thread;
    };

    class Raw : public QLocalSocket {
    public:
        explicit Raw(const QString &name) {
            connectToServer(name);
            connected = waitForConnected(2000);
        }
        bool connected = false;
    };
} // namespace

class TestStartup : public QObject {
    Q_OBJECT

private slots:
    void sortsTheArguments();
    void aValueIsNotAFile();
    void requestsSurviveTheWay_data();
    void requestsSurviveTheWay();
    void ignoresOtherLines();
    void theInboxKeepsEverything();
    void theInboxDoesNotNest();

    void channelTellsLinesInOrder();
    void channelTakesALastLineWithoutBreak();
    void channelCarriesALargeLink();
    void channelCutsOffAFlood();
    void aDialogDoesNotLoseLines();
    void theOwnerCanAnswer();
    void nobodyListens();
    void anUntrustedListenerGetsNothing();
    void canBeClosedAndOpenedAgain();

    void choosesTheTranslation_data();
    void choosesTheTranslation();
};

void TestStartup::sortsTheArguments() {
    QTemporaryDir folder;
    QFile file(folder.filePath("Мой сервер.json"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    const auto line = CommandLine::parse({"FenOsa.exe", "-tray", "fenosa://add/AAA", "Мой сервер.json", "-appdata", "D:/data", "throne://addsub/BBB",
                                          "missing.json", ".", "", QUrl::fromLocalFile(file.fileName()).toString(), "--api-listen=1:2"},
                                         QDir(folder.path()));
    QCOMPARE(line.program, "FenOsa.exe");
    QCOMPARE(line.options, QStringList({"-tray", "-appdata", "D:/data", "--api-listen=1:2"}));
    QCOMPARE(line.request.links, QStringList({"fenosa://add/AAA", "throne://addsub/BBB"}));
    const auto path = QFileInfo(file.fileName()).absoluteFilePath();
    QCOMPARE(line.request.files, QStringList({path, path}));
    QCOMPARE(line.withoutRequest(), QStringList({"FenOsa.exe", "-tray", "-appdata", "D:/data", "--api-listen=1:2"}));
}

void TestStartup::aValueIsNotAFile() {
    QTemporaryDir folder;
    QFile file(folder.filePath("key"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    const auto line = CommandLine::parse({"FenOsa", "--api-key-file", "key", "-appdata", "-tray", "-unknown", "key"}, QDir(folder.path()));
    QCOMPARE(line.options, QStringList({"--api-key-file", "key", "-appdata", "-tray", "-unknown"}));
    QCOMPARE(line.request.files.size(), 1);
    QVERIFY(CommandLine::parse({}).request.isEmpty());
    QCOMPARE(CommandLine::parse({}).program, QString());
}

void TestStartup::requestsSurviveTheWay_data() {
    QTest::addColumn<LaunchRequest>("request");
#ifdef Q_OS_WIN
    const QString root = "C:/";
#else
    const QString root = "/";
#endif
    QTest::newRow("empty") << LaunchRequest{};
    QTest::newRow("links") << LaunchRequest{{"fenosa://add/AAA", "throne://route/B%20B"}, {}};
    QTest::newRow("files") << LaunchRequest{{"fenosa://add/A"}, {root + "Сервер №1 100%.json", root + "a#b?c.txt", root + "two\nlines.txt"}};
}

void TestStartup::requestsSurviveTheWay() {
    QFETCH(LaunchRequest, request);
    LaunchRequest received;
    for (const auto &line : request.toLines()) {
        QVERIFY(!line.contains('\n'));
        received.add(LaunchRequest::fromLine(line));
    }
    QCOMPARE(received.links, request.links);
    QCOMPARE(received.files, request.files);
}

void TestStartup::ignoresOtherLines() {
    for (const auto *line : {"", "HELLO gui", "https://example.com/sub", "vless://x@y:1", "fenosa", "fenosa:/add", "://"})
        QVERIFY2(LaunchRequest::fromLine(line).isEmpty(), line);
}

void TestStartup::theInboxKeepsEverything() {
    LaunchInbox inbox;
    inbox.put({{"fenosa://add/1"}, {}});
    inbox.put({});
    inbox.put({{"fenosa://add/2"}, {"file"}});
    const auto waiting = inbox.takeAll();
    QCOMPARE(waiting.links, QStringList({"fenosa://add/1", "fenosa://add/2"}));
    QVERIFY(inbox.takeAll().isEmpty());

    inbox.put(waiting);
    LaunchRequest got;
    int calls = 0;
    inbox.deliverTo([&](const LaunchRequest &request) { got.add(request); ++calls; });
    QCOMPARE(got, waiting);
    inbox.put({{"fenosa://add/3"}, {}});
    inbox.put({});
    QCOMPARE(got.links.last(), "fenosa://add/3");
    QCOMPARE(calls, 2);
}

void TestStartup::theInboxDoesNotNest() {
    LaunchInbox inbox;
    QStringList order;
    int depth = 0;
    inbox.deliverTo([&](const LaunchRequest &request) {
        QCOMPARE(++depth, 1);
        order << request.links;
        // The question about the first link is open when the second one comes.
        if (order.size() == 1) inbox.put({{"second"}, {}});
        --depth;
    });
    inbox.put({{"first"}, {}});
    QCOMPARE(order, QStringList({"first", "second"}));
}

void TestStartup::channelTellsLinesInOrder() {
    InstanceChannel channel(uniqueName(), QLocalServer::UserAccessOption);
    QVERIFY2(channel.open(), qPrintable(channel.error()));
    QStringList lines;
    int visits = 0;
    connect(&channel, &InstanceChannel::visited, this, [&] { ++visits; });
    connect(&channel, &InstanceChannel::lineReceived, this, [&](QLocalSocket *, const QString &line) { lines << line; });
    {
        Copy copy(channel.name(), {"fenosa://add/1", "", "  Привет  ", "fenosa://add/2"});
        QTRY_COMPARE(lines, QStringList({"fenosa://add/1", "Привет", "fenosa://add/2"}));
        QTRY_VERIFY(copy.sent);
    }
    // Without a request the later copy only wakes the window.
    Copy copy(channel.name(), {});
    QTRY_COMPARE(visits, 2);
    QTRY_VERIFY(copy.sent);
    QCOMPARE(lines.size(), 3);
}

void TestStartup::channelTakesALastLineWithoutBreak() {
    InstanceChannel channel(uniqueName(), QLocalServer::UserAccessOption);
    QVERIFY(channel.open());
    QStringList lines;
    connect(&channel, &InstanceChannel::lineReceived, this, [&](QLocalSocket *, const QString &line) { lines << line; });
    Raw raw(channel.name());
    QVERIFY(raw.connected);
    raw.write("one\nfenosa://a");
    raw.flush();
    QTRY_COMPARE(lines, QStringList("one"));
    raw.write("dd/1");
    raw.flush();
    raw.disconnectFromServer();
    QTRY_COMPARE(lines, QStringList({"one", "fenosa://add/1"}));
}

void TestStartup::channelCarriesALargeLink() {
    InstanceChannel channel(uniqueName(), QLocalServer::UserAccessOption);
    QVERIFY(channel.open());
    QStringList lines;
    connect(&channel, &InstanceChannel::lineReceived, this, [&](QLocalSocket *, const QString &line) { lines << line; });
    const QString large = "fenosa://add/" + QString(3 * 1024 * 1024, 'A');
    Copy copy(channel.name(), {large, "fenosa://add/last"});
    // The owner is busy at first, as it is while it starts.
    QTest::qSleep(600);
    QTRY_COMPARE_WITH_TIMEOUT(lines.size(), 2, 10000);
    QVERIFY(lines.first() == large);
    QCOMPARE(lines.last(), "fenosa://add/last");
}

void TestStartup::channelCutsOffAFlood() {
    InstanceChannel channel(uniqueName(), QLocalServer::UserAccessOption);
    QVERIFY(channel.open());
    QStringList lines;
    connect(&channel, &InstanceChannel::lineReceived, this, [&](QLocalSocket *, const QString &line) { lines << line; });
    QTest::ignoreMessage(QtWarningMsg, "Another copy sent too much and was cut off");
    Raw raw(channel.name());
    QVERIFY(raw.connected);
    raw.write(QByteArray(InstanceChannel::kLimit + 1024 * 1024, 'x'));
    QTRY_COMPARE_WITH_TIMEOUT(raw.state(), QLocalSocket::UnconnectedState, 10000);
    QVERIFY(lines.isEmpty());
}

void TestStartup::aDialogDoesNotLoseLines() {
    InstanceChannel channel(uniqueName(), QLocalServer::UserAccessOption);
    QVERIFY(channel.open());
    QStringList lines;
    connect(&channel, &InstanceChannel::lineReceived, this, [&](QLocalSocket *visitor, const QString &line) {
        QVERIFY(visitor != nullptr);
        lines << line;
        if (line != "1") return;
        // The visitor leaves and its socket would be deleted while a dialog about the first line is open.
        QEventLoop dialog;
        QTimer::singleShot(400, &dialog, &QEventLoop::quit);
        dialog.exec();
    });
    Copy copy(channel.name(), {"1", "2", "3"});
    QTRY_COMPARE(lines, QStringList({"1", "2", "3"}));
}

void TestStartup::theOwnerCanAnswer() {
    InstanceChannel channel(uniqueName(), QLocalServer::UserAccessOption);
    QVERIFY(channel.open());
    connect(&channel, &InstanceChannel::lineReceived, this, [&](QLocalSocket *visitor, const QString &line) {
        visitor->write("re: " + line.toUtf8() + '\n');
        visitor->disconnectFromServer();
    });
    Raw raw(channel.name());
    raw.write("HEALTH\n");
    raw.flush();
    QTRY_VERIFY(raw.canReadLine());
    QCOMPARE(raw.readLine(), "re: HEALTH\n");
    QTRY_COMPARE(raw.state(), QLocalSocket::UnconnectedState);
}

void TestStartup::nobodyListens() {
    QVERIFY(!InstanceChannel::send(uniqueName(), {"fenosa://add/1"}));
}

void TestStartup::anUntrustedListenerGetsNothing() {
    InstanceChannel channel(uniqueName(), QLocalServer::UserAccessOption);
    QVERIFY(channel.open());
    int visits = 0;
    QStringList lines;
    connect(&channel, &InstanceChannel::visited, this, [&] { ++visits; });
    connect(&channel, &InstanceChannel::lineReceived, this, [&](QLocalSocket *, const QString &line) { lines << line; });
    qintptr asked = -1;
    QVERIFY(!InstanceChannel::send(channel.name(), {"secret"}, [&](qintptr descriptor) { asked = descriptor; return false; }));
    QVERIFY(asked != -1);
    QTRY_COMPARE(visits, 1);
    QTest::qWait(100);
    QVERIFY(lines.isEmpty());
}

void TestStartup::canBeClosedAndOpenedAgain() {
    InstanceChannel channel(uniqueName(), QLocalServer::UserAccessOption);
    QVERIFY(channel.open());
    channel.close();
    QVERIFY(!InstanceChannel::send(channel.name(), {}));
    channel.close();
    QVERIFY2(channel.open(), qPrintable(channel.error()));
    QVERIFY(InstanceChannel::send(channel.name(), {}));
}

void TestStartup::choosesTheTranslation_data() {
    QTest::addColumn<Language>("choice");
    QTest::addColumn<QString>("system");
    QTest::addColumn<QString>("expected");
    QTest::newRow("english") << Language::English << "ru_RU" << "";
    QTest::newRow("russian") << Language::Russian << "en_US" << "ru_RU";
    QTest::newRow("system, Russia") << Language::System << "ru_RU" << "ru_RU";
    QTest::newRow("system, Kazakhstan") << Language::System << "ru_KZ" << "ru_RU";
    QTest::newRow("system, Germany") << Language::System << "de_DE" << "";
    QTest::newRow("Chinese of earlier versions, Russia") << Language(2) << "ru_RU" << "ru_RU";
    QTest::newRow("Chinese of earlier versions, China") << Language(2) << "zh_CN" << "";
    QTest::newRow("a number from a later version") << Language(99) << "ru_RU" << "ru_RU";
}

void TestStartup::choosesTheTranslation() {
    QFETCH(Language, choice);
    QFETCH(QString, system);
    QTEST(translationFor(choice, QLocale(system)), "expected");
}

QTEST_GUILESS_MAIN(TestStartup)
#include "tst_startup.moc"
