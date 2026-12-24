// FenOsa · 2026-12-23 · GPL-3.0
#include <QtTest>

#include "include/engine/connection/RestartHints.h"
#include "include/engine/supervisor/LastWords.h"
#include "include/engine/supervisor/RestartPolicy.h"

using namespace Engine;

namespace {
    constexpr qint64 kNow = 5'000'000;
    constexpr std::optional<qint64> kNeverConnected;

    QString lastWordsOf(const QByteArray &output) {
        LastWords words;
        words.add(1, output);
        return words.of(1);
    }
} // namespace

class TestConnection : public QObject {
    Q_OBJECT

private slots:
    // ---- When the core is started again

    void waitsLongerAfterEachFailure() {
        RestartPolicy policy;
        QList<int> delays;
        for (int i = 0; i < 9; ++i) {
            policy.noteExit(kNeverConnected, kNow);
            delays << policy.delayMs();
        }
        QCOMPARE(delays, (QList<int>{500, 1000, 2000, 4000, 8000, 16000, 30000, 30000, 30000}));
    }

    void stopsWhenItNeverConnects() {
        RestartPolicy policy;
        for (int i = 0; i < 4; ++i) policy.noteExit(kNeverConnected, kNow);
        QVERIFY(!policy.givesUp(true));
        QVERIFY(!policy.givesUp(false));
        policy.noteExit(kNeverConnected, kNow);
        QVERIFY(policy.givesUp(true));
        QCOMPARE(policy.failedStarts(), 5);
        policy.startOver();
        QVERIFY(!policy.givesUp(false));
        QCOMPARE(policy.failures(), 0);
    }

    // It does connect, so it is worth another try as long as there is a profile for it.
    void aCoreThatConnectsIsKeptForAProfile() {
        RestartPolicy policy;
        for (int i = 0; i < 7; ++i) {
            policy.noteServing();
            policy.noteExit(1000, kNow + i * 60'000);
        }
        QVERIFY(!policy.givesUp(true));
        QVERIFY(policy.givesUp(false));
        QVERIFY(!policy.neverConnects());
    }

    void aLongRunIsNotOneMoreFailure() {
        RestartPolicy policy;
        for (int i = 0; i < 4; ++i) policy.noteExit(kNeverConnected, kNow);
        policy.noteServing();
        policy.noteExit(RestartPolicy::stableMs, kNow);
        QCOMPARE(policy.failures(), 1);
        QCOMPARE(policy.delayMs(), 500);
        policy.noteExit(RestartPolicy::stableMs - 1, kNow);
        QCOMPARE(policy.failures(), 2);
    }

    void twoCrashesInARowPointAtTheProfile() {
        RestartPolicy policy;
        policy.noteExit(3000, kNow);
        QVERIFY(!policy.suspectsProfile());
        policy.noteExit(3000, kNow + RestartPolicy::suspicionMs - 1);
        QVERIFY(policy.suspectsProfile());
        // A new pair is needed for the next suspicion.
        policy.noteExit(3000, kNow + RestartPolicy::suspicionMs);
        QVERIFY(!policy.suspectsProfile());
        policy.noteExit(3000, kNow + 2 * RestartPolicy::suspicionMs);
        QVERIFY(!policy.suspectsProfile());
    }

    void aFailedStartIsNotTheProfilesFault() {
        RestartPolicy policy;
        policy.noteExit(3000, kNow);
        policy.noteExit(kNeverConnected, kNow + 1000);
        QVERIFY(!policy.suspectsProfile());
        // It does not come between two crashes either.
        policy.noteExit(3000, kNow + 2000);
        QVERIFY(policy.suspectsProfile());
    }

    // ---- What the core said before it went down

    void lastMessageIsTheReason() {
        QCOMPARE(lastWordsOf("first\n2026/12/23 10:20:30.123456 listen udp :53: in use\r\n\n   indented\n"), "listen udp :53: in use");
        QCOMPARE(lastWordsOf("one\nno line end"), "no line end");
        QCOMPARE(lastWordsOf(""), QString());
    }

    void firstPanicWinsOverItsStack() {
        QCOMPARE(lastWordsOf("starting\npanic: runtime error: index out of range [3]\n\ngoroutine 1 [running]:\nmain.main()\n\t/x.go:3 +0x1\n"
                             "panic: another\nexit status 2\n"),
                 "panic: runtime error: index out of range [3]");
        QVERIFY(LastWords::IsPanic("fatal error: all goroutines are asleep"));
        QVERIFY(LastWords::IsPanic("Core panicked: x"));
        QVERIFY(!LastWords::IsPanic("a panic: x"));
    }

    void dumpsAreNoMessages() {
        QCOMPARE(lastWordsOf("the reason\ngoroutine 7 [select]:\nrax    0x7ff61234\nr10 0x0\n"), "the reason");
    }

    void piecesOfAnySizeMakeTheSameLines() {
        const QByteArray output = "2026/12/23 10:20:30 one\nthe second line\n  stack\n";
        for (int size = 1; size < 9; ++size) {
            LastWords words;
            for (qsizetype at = 0; at < output.size(); at += size) words.add(4, output.mid(at, size));
            QCOMPARE(words.of(4), "the second line");
        }
    }

    void eachLaunchHasItsOwn() {
        LastWords words;
        words.add(1, "panic: old\n");
        QCOMPARE(words.of(2), QString());
        words.add(2, "new\n");
        QCOMPARE(words.of(2), "new");
        QCOMPARE(words.of(1), QString());
    }

    void oneShortLine() {
        QCOMPARE(LastWords::Shortened(" a\tb\x1b\n  c "), "a b c");
        const auto line = LastWords::Shortened(QString(301, u'x'));
        QCOMPARE(line.size(), 300);
        QVERIFY(line.endsWith("x..."));
        QCOMPARE(LastWords::Shortened(QString(300, u'x')), QString(300, u'x'));
        // Without an end it is no message, and not kept.
        LastWords words;
        words.add(1, QByteArray(5000, 'x'));
        words.add(1, "\nafter\n");
        QCOMPARE(words.of(1), "after");
    }

    // ---- «Restart to apply»

    void hintsKeepTheirOrderAndGoOnce() {
        RestartHints hints;
        QVERIFY(hints.isEmpty());
        QVERIFY(hints.note(RestartReason(1)));
        QVERIFY(hints.note(RestartReason(0)));
        QVERIFY(!hints.note(RestartReason(1)));
        QCOMPARE(hints.reasons(), (QList<RestartReason>{RestartReason(1), RestartReason(0)}));
        QVERIFY(hints.forget());
        QVERIFY(!hints.forget());
        QVERIFY(hints.isEmpty());
    }

    // The configuration was built before the change, so the start does not contain it.
    void aChangeDuringTheStartStays() {
        RestartHints hints;
        hints.note(RestartReason(0));
        hints.note(RestartReason(1));
        const auto built = hints.now();
        hints.note(RestartReason(1));
        QVERIFY(hints.forgetUntil(built));
        QCOMPARE(hints.reasons(), QList<RestartReason>{RestartReason(1)});
    }
};

QTEST_GUILESS_MAIN(TestConnection)
#include "tst_connection.moc"
