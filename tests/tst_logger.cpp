// FenOsa · 2026-12-22 · GPL-3.0
#include <QtTest>

#include "include/base/Log.h"

using namespace Qt::StringLiterals;
using Logging::Level;

// The logger is one per process, so the tests below are one story and run in this order.
class TestLogger : public QObject {
    Q_OBJECT

    QTemporaryDir data;

    static QByteArray read(const QString &path) {
        QFile file(path);
        return file.open(QFile::ReadOnly) ? file.readAll() : QByteArray();
    }

    static void write(const QString &path, const QByteArray &text) {
        QVERIFY(QDir().mkpath(QFileInfo(path).path()));
        QFile file(path);
        QVERIFY(file.open(QFile::WriteOnly));
        file.write(text);
    }

    [[nodiscard]] QString log(const QString &name = u"fenosa.log"_s) const { return data.filePath(u"logs/"_s + name); }

private slots:
    void levelNames() {
        for (const auto level : {Level::Trace, Level::Debug, Level::Info, Level::Warn, Level::Error, Level::Fatal, Level::Off}) {
            QCOMPARE(Logging::LevelFromString(Logging::LevelToString(level)), level);
        }
        QCOMPARE(Logging::LevelFromString(u" Warning "_s), Level::Warn);
        QCOMPARE(Logging::LevelFromString(u"panic"_s), Level::Fatal);
        QCOMPARE(Logging::LevelFromString(u"none"_s), Level::Off);
        QCOMPARE(Logging::LevelFromString(u"?"_s), Level::Debug);
    }

    void startsAfterACrash() {
        LOG_INFO(u"before the folder is known"_s);
        write(log(), "the crashed session");
        write(log(u"running.marker"_s), "pid=1");
        for (int i = 0; i < 7; ++i) write(data.filePath(u"crashes/%1.dmp"_s.arg(i)), "x");
        write(data.filePath(u"crashes/keep.other"_s), "x");
        Logging::Init(data.path());
        QVERIFY(Logging::PreviousSessionCrashed());
        QVERIFY(QFileInfo(Logging::PreviousSessionLogPath()).fileName().startsWith(u"crashed-"_s));
        QCOMPARE(read(Logging::PreviousSessionLogPath()), "the crashed session"_ba);
        QCOMPARE(QDir(Logging::CrashDir()).entryList({u"*.dmp"_s}).size(), 5);
        QVERIFY(QFile::exists(data.filePath(u"crashes/keep.other"_s)));
        const auto text = read(log());
        QVERIFY(text.startsWith("===== FenOsa session start ====="));
        QVERIFY(text.contains("previous session did not shut down cleanly; its log was kept at"));
        QVERIFY(text.indexOf("before the folder is known") > text.indexOf("did not shut down cleanly"));
        QCOMPARE(QDir(Logging::LogDir()), QDir(data.filePath(u"logs"_s)));
    }

    void linesHaveLevelAndPlace() {
        LOG_WARN(u"careful"_s);
        const auto lines = read(log()).trimmed().split('\n');
        const QRegularExpression shape(uR"(^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3} \[WRN\] \[[0-9a-f]+\] tst_logger\.cpp:\d+ \| careful$)"_s);
        QVERIFY2(shape.match(QString::fromUtf8(lines.constLast().trimmed())).hasMatch(), lines.constLast().constData());
    }

    void levelFilters() {
        Logging::SetLevel(Level::Warn);
        QCOMPARE(Logging::GetLevel(), Level::Warn);
        QVERIFY(!Logging::IsEnabled(Level::Info));
        LOG_INFO(u"hidden line"_s);
        Logging::WriteUserLog(u"hidden too"_s);
        Logging::SetLevel(Level::Debug);
        Logging::WriteUserLog(u"  first \n\n second"_s);
        const auto files = Logging::LogFiles(); // flushes
        QCOMPARE(files, QStringList{log()});
        const auto text = read(log());
        QVERIFY(!text.contains("hidden"));
        QVERIFY(text.contains("| [ui] first"));
        QVERIFY(text.contains("| [ui] second"));
        const auto recent = Logging::RecentLines(2);
        QCOMPARE(recent.size(), 2);
        QVERIFY(recent.at(0).endsWith(u"[ui] first"_s) && recent.at(1).endsWith(u"[ui] second"_s));
        const QByteArray *raw[3];
        QCOMPARE(Logging::RecentLinesRaw(raw, 3), 3);
        QVERIFY(raw[2]->endsWith("[ui] second") && raw[0]->endsWith("careful"));
    }

    void rotates() {
        const QString big(1024 * 1024, u'x');
        for (int i = 0; i < 18; ++i) Logging::Write(Level::Info, QString::number(i) + big);
        const auto files = Logging::LogFiles();
        QCOMPARE(files, (QStringList{log(u"fenosa.log.3"_s), log(u"fenosa.log.2"_s), log(u"fenosa.log.1"_s), log()}));
        QVERIFY(!QFile::exists(log(u"fenosa.log.4"_s)));
        QVERIFY(read(files.at(2)).contains("| 15xxx"));
        QVERIFY(read(files.at(3)).contains("| 17xxx"));
        QCOMPARE(Logging::RecentLines().size(), qMin(int(Logging::MAX_RECENT_LINES), int(Logging::RecentLines().size())));
        for (int i = 0; i < 450; ++i) LOG_INFO(QString::number(i));
        QCOMPARE(Logging::RecentLines().size(), int(Logging::MAX_RECENT_LINES));
        QVERIFY(Logging::RecentLines().constFirst().endsWith(u"| 50"_s));
    }

    void qtMessagesGetIn() {
        Logging::InstallQtMessageHandler();
        qWarning("from qt");
        qInstallMessageHandler(nullptr);
        QVERIFY(read(log()).contains("[WRN]"));
        QVERIFY(Logging::RecentLines(1).constFirst().endsWith(u"| from qt"_s));
    }

    void endsClean() {
        QVERIFY(QFile::exists(log(u"running.marker"_s)));
        Logging::Shutdown();
        QVERIFY(!QFile::exists(log(u"running.marker"_s)));
        QVERIFY(read(log()).trimmed().endsWith("===== FenOsa session end (clean) ====="));
        Logging::Init(data.path());
        QVERIFY(!Logging::PreviousSessionCrashed());
        QVERIFY(!read(log()).contains("did not shut down cleanly"));
        QCOMPARE(Logging::LogFiles().constLast(), log());
        Logging::Shutdown();
    }
};

QTEST_GUILESS_MAIN(TestLogger)
#include "tst_logger.moc"
