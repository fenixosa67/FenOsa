// FenOsa · 2026-12-23 · GPL-3.0
// Who owns a data folder, and what a second start does about it.
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <cstdio>

#include "include/startup/DataFolder.h"
#include "include/startup/FolderClaim.h"
#include "include/startup/FolderLock.h"
#include "include/startup/LaunchMode.h"
#include "include/startup/PreviousCopy.h"

using namespace Fenosa;
using namespace std::chrono_literals;

namespace {
    // Another copy of the program, which owns a folder until its input ends.
    class OtherCopy : public QProcess {
    public:
        OtherCopy(const QString &folder, const QString &mode) {
            start(QCoreApplication::applicationFilePath(), {"--own", folder, mode});
            ready = waitForReadyRead(10'000);
        }
        ~OtherCopy() override { leave(); }
        void leave() {
            closeWriteChannel();
            waitForFinished(10'000);
        }
        bool ready = false;
    };

    int ownFolder(const QString &folder, const QString &mode) {
        FolderLock lock;
        if (lock.take(folder, mode) != FolderLock::Result::Taken) return 1;
        std::puts("mine");
        std::fflush(stdout);
        while (std::getchar() != EOF) {}
        return 0;
    }

    Launch launch(std::vector<const char *> arguments) {
        arguments.insert(arguments.begin(), "FenOsa");
        return launchMode(int(arguments.size()), arguments.data());
    }

    // Stands in for the program that owns the folder.
    struct Owner {
        int asked = 0;
        QStringList got;
        std::function<bool()> answers = [] { return false; };
        qint64 headless = 0;

        Neighbours neighbours() {
            Neighbours all;
            all.handOver = [this](const QStringList &request) {
                asked++;
                if (!answers()) return false;
                got = request;
                return true;
            };
            all.headlessPid = [this] { return headless; };
            return all;
        }
    };

    constexpr Patience kShort{.previousCopy = 300ms, .owner = 200ms, .step = 10ms};
    const QStringList kRequest{"https://example.com/link"};
} // namespace

class TestFolder : public QObject {
    Q_OBJECT

private slots:
    void init() {
        m_temp = std::make_unique<QTemporaryDir>();
        m_config = m_temp->path();
    }

    void tellsTheModes();
    void theEnvironmentMeansHeadless_data();
    void theEnvironmentMeansHeadless();

    void choosesTheNamedFolder();
    void choosesTheUsersFolder_data();
    void choosesTheUsersFolder();
    void theChannelKeepsItsName();

    void oneOwnerAtATime();
    void theNoteOutlivesTheOwner();
    void readsAnyNote_data();
    void readsAnyNote();
    void anUnusableFolderFails();
    void theLockEndsWithTheProcess();

    void takesAFreeFolder();
    void handsOverToTheOwner();
    void waitsForAnOwnerThatStarts();
    void takesOverFromAnOwnerThatLeaves();
    void givesUpOnASilentOwner();
    void leavesAHeadlessOwnerAlone();
    void findsAVersionWithoutTheLock();
    void aHeadlessStartDoesNotAsk();
    void waitsForTheCopyBefore();

private:
    std::unique_ptr<QTemporaryDir> m_temp;
    QString m_config;
};

void TestFolder::tellsTheModes() {
    qunsetenv("FENOSA_HEADLESS");
    QCOMPARE(launch({}).mode, LaunchMode::Window);
    QCOMPARE(launch({"-tray", "vless://x"}).mode, LaunchMode::Window);
    QCOMPARE(launch({"--headless"}).mode, LaunchMode::Headless);
    QCOMPARE(launch({"-headless"}).mode, LaunchMode::Headless);
    QCOMPARE(launch({"--headless", "--check"}).mode, LaunchMode::Client);
    QCOMPARE(launch({"--health"}).mode, LaunchMode::Client);
    QCOMPARE(launch({"--print-connection"}).mode, LaunchMode::Client);
    QCOMPARE(launch({"--headless", "-dump-configs", "out"}).mode, LaunchMode::DumpConfigs);
    QVERIFY(launch({"--service"}).service);
    QVERIFY(!launch({"--headless"}).service);
}

void TestFolder::theEnvironmentMeansHeadless_data() {
    QTest::addColumn<bool>("headless");
    for (const auto *yes : {"1", "true", "yes", "on", "anything"}) QTest::newRow(yes) << true;
    for (const auto *no : {"", "0", "false", "FALSE", "no", "off"}) QTest::newRow(no) << false;
}

void TestFolder::theEnvironmentMeansHeadless() {
    QFETCH(bool, headless);
    qputenv("FENOSA_HEADLESS", QTest::currentDataTag());
    const auto mode = launch({}).mode;
    qunsetenv("FENOSA_HEADLESS");
    QCOMPARE(mode, headless ? LaunchMode::Headless : LaunchMode::Window);
}

void TestFolder::choosesTheNamedFolder() {
    const auto folder = DataFolder::choose({"FenOsa", "-appdata", "some/data", "-tray"}, QDir(m_config));
    QCOMPARE(folder.root.absolutePath(), m_config + "/some/data");
    QCOMPARE(folder.config, m_config + "/some/data/config");
    QVERIFY(folder.own);
    QVERIFY(QDir(folder.config).exists());
}

void TestFolder::choosesTheUsersFolder_data() {
    QTest::addColumn<QStringList>("arguments");
    QTest::newRow("nothing said") << QStringList{"FenOsa"};
    QTest::newRow("the option of old shortcuts") << QStringList{"FenOsa", "-appdata"};
    QTest::newRow("another option after it") << QStringList{"FenOsa", "-appdata", "-tray"};
}

void TestFolder::choosesTheUsersFolder() {
    QFETCH(QStringList, arguments);
    const auto folder = DataFolder::choose(arguments, QDir(m_config));
    QVERIFY(!folder.own);
    QCOMPARE(folder.root.absolutePath(), QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));
    QCOMPARE(folder.root.dirName(), QStringLiteral("FenOsa"));
}

// A new version has to find an old one that is running.
void TestFolder::theChannelKeepsItsName() {
    DataFolder folder;
    folder.root = QDir("/fenosa/test");
    const auto name = folder.channelName();
    auto expected = QCryptographicHash::hash(folder.root.absolutePath().toUtf8(), QCryptographicHash::Md5)
                        .toBase64(QByteArray::KeepTrailingEquals | QByteArray::Base64Encoding);
    expected = expected.replace('+', '0').replace('/', '1').replace("=", "");
    QCOMPARE(name, "fenosa-" + QString::fromLatin1(expected));
    QCOMPARE(name.size(), 7 + 22);
}

void TestFolder::oneOwnerAtATime() {
    FolderLock first, second;
    QCOMPARE(first.take(m_config, "gui"), FolderLock::Result::Taken);
    QVERIFY(first.held());
    QCOMPARE(second.take(m_config, "headless"), FolderLock::Result::Busy);
    QVERIFY(!second.held());
    const auto owner = FolderLock::owner(m_config);
    QCOMPARE(owner.mode, QStringLiteral("gui")); // the refused one has not written over it
    QCOMPARE(owner.pid, QCoreApplication::applicationPid());
    first.release();
    QCOMPARE(second.take(m_config, "headless"), FolderLock::Result::Taken);
    QCOMPARE(FolderLock::owner(m_config).mode, QStringLiteral("headless"));
}

void TestFolder::theNoteOutlivesTheOwner() {
    {
        FolderLock lock;
        QCOMPARE(lock.take(m_config, "gui"), FolderLock::Result::Taken);
    }
    QCOMPARE(FolderLock::owner(m_config).pid, QCoreApplication::applicationPid());
}

void TestFolder::readsAnyNote_data() {
    QTest::addColumn<QByteArray>("note");
    QTest::addColumn<QString>("text");
    const auto since = QDateTime::fromSecsSinceEpoch(1'700'000'000).toString("yyyy-MM-dd HH:mm:ss");
    QTest::newRow("ours") << QByteArray(R"({"mode":"headless","pid":12,"started":1700000000})")
                          << "headless (PID 12, since " + since + ")";
    QTest::newRow("empty") << QByteArray() << "another FenOsa";
    QTest::newRow("not JSON") << QByteArray("12") << "another FenOsa";
    QTest::newRow("cut off") << QByteArray(R"({"mode":"gui","pi)") << "another FenOsa";
}

void TestFolder::readsAnyNote() {
    QFETCH(QByteArray, note);
    QFile file(FolderLock::path(m_config));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(note);
    file.close();
    QTEST(FolderLock::owner(m_config).text(), "text");
}

void TestFolder::anUnusableFolderFails() {
    FolderLock lock;
    QCOMPARE(lock.take(m_config + "/missing", "gui"), FolderLock::Result::Failed);
    QVERIFY(!lock.problem().isEmpty());
    QVERIFY(!lock.held());
    // The program starts all the same: some network folders know no locks.
    Owner nobody;
    QStringList arguments;
    const auto claim = claimFolder(lock, m_config + "/missing", {}, PreviousCopy(arguments), nobody.neighbours(), kShort);
    QCOMPARE(claim.outcome, Claim::Outcome::Ours);
}

void TestFolder::theLockEndsWithTheProcess() {
    OtherCopy other(m_config, "gui");
    QVERIFY(other.ready);
    FolderLock lock;
    QCOMPARE(lock.take(m_config, "gui"), FolderLock::Result::Busy);
    QCOMPARE(FolderLock::owner(m_config).pid, other.processId());
    other.kill();
    QVERIFY(other.waitForFinished());
    QTRY_COMPARE(lock.take(m_config, "gui"), FolderLock::Result::Taken);
}

void TestFolder::takesAFreeFolder() {
    FolderLock lock;
    Owner nobody;
    QStringList arguments;
    QCOMPARE(claimFolder(lock, m_config, kRequest, PreviousCopy(arguments), nobody.neighbours(), kShort).outcome, Claim::Outcome::Ours);
    QVERIFY(lock.held());
}

void TestFolder::handsOverToTheOwner() {
    FolderLock theirs, lock;
    theirs.take(m_config, "gui");
    Owner owner;
    owner.answers = [] { return true; };
    QStringList arguments;
    const auto claim = claimFolder(lock, m_config, kRequest, PreviousCopy(arguments), owner.neighbours(), kShort);
    QCOMPARE(claim.outcome, Claim::Outcome::HandedOver);
    QCOMPARE(owner.got, kRequest);
}

void TestFolder::waitsForAnOwnerThatStarts() {
    FolderLock theirs, lock;
    theirs.take(m_config, "gui");
    Owner owner;
    owner.answers = [&] { return owner.asked == 4; };
    QStringList arguments;
    const auto claim = claimFolder(lock, m_config, kRequest, PreviousCopy(arguments), owner.neighbours(), kShort);
    QCOMPARE(claim.outcome, Claim::Outcome::HandedOver);
    QCOMPARE(owner.got, kRequest);
}

void TestFolder::takesOverFromAnOwnerThatLeaves() {
    FolderLock theirs, lock;
    theirs.take(m_config, "gui");
    Owner owner;
    owner.answers = [&] {
        if (owner.asked == 3) theirs.release();
        return false;
    };
    QStringList arguments;
    const auto claim = claimFolder(lock, m_config, kRequest, PreviousCopy(arguments), owner.neighbours(), kShort);
    QCOMPARE(claim.outcome, Claim::Outcome::Ours);
    QVERIFY(lock.held());
}

void TestFolder::givesUpOnASilentOwner() {
    FolderLock theirs, lock;
    theirs.take(m_config, "gui");
    Owner owner;
    QStringList arguments;
    auto claim = claimFolder(lock, m_config, kRequest, PreviousCopy(arguments), owner.neighbours(), kShort);
    QCOMPARE(claim.outcome, Claim::Outcome::Taken);
    QCOMPARE(claim.pid, QCoreApplication::applicationPid());
    // Its note may be damaged, but it says itself that it is headless.
    owner.headless = 77;
    claim = claimFolder(lock, m_config, kRequest, PreviousCopy(arguments), owner.neighbours(), kShort);
    QCOMPARE(claim.outcome, Claim::Outcome::TakenByHeadless);
    QCOMPARE(claim.pid, 77);
}

void TestFolder::leavesAHeadlessOwnerAlone() {
    FolderLock theirs, lock;
    theirs.take(m_config, "headless");
    Owner owner;
    owner.answers = [] { return true; };
    QStringList arguments;
    const auto claim = claimFolder(lock, m_config, kRequest, PreviousCopy(arguments), owner.neighbours(), kShort);
    QCOMPARE(claim.outcome, Claim::Outcome::TakenByHeadless);
    QCOMPARE(claim.pid, QCoreApplication::applicationPid());
    QCOMPARE(owner.asked, 0);
}

void TestFolder::findsAVersionWithoutTheLock() {
    FolderLock lock;
    Owner old;
    old.answers = [] { return true; };
    QStringList arguments;
    QCOMPARE(claimFolder(lock, m_config, kRequest, PreviousCopy(arguments), old.neighbours(), kShort).outcome, Claim::Outcome::HandedOver);
    QCOMPARE(old.got, kRequest);
    // Without a window its name is believed only when the socket is known to be the user's.
    old.asked = 0;
    auto neighbours = old.neighbours();
    neighbours.trustOldSocket = [] { return false; };
    QCOMPARE(claimFolderHeadless(lock, m_config, PreviousCopy(arguments), neighbours, kShort).outcome, Claim::Outcome::Ours);
    QCOMPARE(old.asked, 0);
}

void TestFolder::aHeadlessStartDoesNotAsk() {
    FolderLock theirs, lock;
    theirs.take(m_config, "gui");
    Owner owner;
    owner.answers = [] { return true; };
    QStringList arguments;
    const auto claim = claimFolderHeadless(lock, m_config, PreviousCopy(arguments), owner.neighbours(), kShort);
    QCOMPARE(claim.outcome, Claim::Outcome::Taken);
    QCOMPARE(claim.pid, QCoreApplication::applicationPid());
    QCOMPARE(owner.asked, 0);
}

void TestFolder::waitsForTheCopyBefore() {
    OtherCopy before(m_config, "gui");
    QVERIFY(before.ready);
    QStringList arguments{"FenOsa", QStringLiteral("-wait_pid=%1").arg(before.processId()), "-tray"};
    // It leaves a moment after we have started.
    before.closeWriteChannel();
    const PreviousCopy previous(arguments);
    QCOMPARE(arguments, QStringList({"FenOsa", "-tray"}));
    QCOMPARE(previous.pid(), before.processId());
    FolderLock lock;
    Owner owner;
    const auto claim = claimFolder(lock, m_config, {}, previous, owner.neighbours(), {.previousCopy = 10s, .owner = 10s, .step = 10ms});
    QCOMPARE(claim.outcome, Claim::Outcome::Ours);
    QVERIFY(lock.held());
    QVERIFY(owner.asked <= 1); // not while the copy before was leaving; at most once afterwards, for a version without the lock
    before.waitForFinished();
    QVERIFY(!previous.running());
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (const auto arguments = QCoreApplication::arguments(); arguments.value(1) == "--own") {
        return ownFolder(arguments.value(2), arguments.value(3));
    }
    QStandardPaths::setTestModeEnabled(true);
    TestFolder test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_folder.moc"
