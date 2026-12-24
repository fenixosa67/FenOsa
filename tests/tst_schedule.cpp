// FenOsa · 2026-12-22 · GPL-3.0
#include <QtTest>

#include "include/schedule/JobClock.h"
#include "include/schedule/JobScheduler.h"

using namespace Fenosa::Schedule;

namespace {
    constexpr qint64 kNow = 1'800'000'000;
    constexpr qint64 kFiveMinutes = 5 * 60;
} // namespace

class TestSchedule : public QObject {
    Q_OBJECT

private slots:
    void neverRunIsDueAtOnce() {
        QCOMPARE(nextRun({0, 0}, kFiveMinutes, kNow), 0);
        QCOMPARE(nextRun({-5}, kFiveMinutes, kNow), 0);
    }

    void waitsOneIntervalAfterTheLatestMark() {
        QCOMPARE(nextRun({kNow - 1000, kNow - 100}, kFiveMinutes, kNow), kNow - 100 + kFiveMinutes);
        QVERIFY(nextRun({kNow - kFiveMinutes}, kFiveMinutes, kNow) <= kNow);
        QVERIFY(nextRun({kNow - kFiveMinutes + 1}, kFiveMinutes, kNow) > kNow);
    }

    // The clock was a year ahead during the last update and has been corrected since.
    void markFromTheFutureDoesNotStopTheJob() {
        const qint64 year = 365 * 86400;
        QCOMPARE(nextRun({kNow + year}, kFiveMinutes, kNow), 0);
        // A failed attempt made after the correction still waits its interval, so a dead link is not fetched every minute.
        QCOMPARE(nextRun({kNow + year, kNow}, kFiveMinutes, kNow), kNow + kFiveMinutes);
    }

    void smallClockCorrectionKeepsTheMark() {
        QCOMPARE(nextRun({kNow + kClockSlack}, kFiveMinutes, kNow), kNow + kClockSlack + kFiveMinutes);
        QCOMPARE(nextRun({kNow + kClockSlack + 1}, kFiveMinutes, kNow), 0);
    }

    void startsOnlyDueJobs() {
        qint64 now = kNow;
        JobScheduler scheduler(nullptr, [&now] { return now; });
        QStringList started;
        connect(&scheduler, &JobScheduler::jobStarted, this, [&started](const QString &title) { started << title; });
        qint64 last = 0;
        int off = 0, silent = 0;
        scheduler.add({"routes", [&last](qint64 at) { return nextRun({last}, kFiveMinutes, at); }, [&last](qint64 at) { last = at; }});
        scheduler.add({"off", [](qint64) { return qint64(-1); }, [&off](qint64) { ++off; }});
        scheduler.add({{}, [](qint64) { return qint64(0); }, [&silent](qint64) { ++silent; }});

        scheduler.checkNow();
        now += kFiveMinutes - 1;
        scheduler.checkNow();
        QCOMPARE(started, QStringList({"routes"}));
        now += 1;
        scheduler.checkNow();
        QCOMPARE(started, QStringList({"routes", "routes"}));
        QCOMPARE(off, 0);
        QCOMPARE(silent, 3);
    }

    void clockSetBackBetweenChecks() {
        qint64 now = kNow;
        JobScheduler scheduler(nullptr, [&now] { return now; });
        qint64 last = 0;
        int runs = 0;
        scheduler.add({{}, [&last](qint64 at) { return nextRun({last}, kFiveMinutes, at); }, [&](qint64 at) { last = at; ++runs; }});
        scheduler.checkNow();
        now -= 7 * 86400;
        scheduler.checkNow();
        scheduler.checkNow();
        QCOMPARE(runs, 2);
        now += kFiveMinutes;
        scheduler.checkNow();
        QCOMPARE(runs, 3);
    }

    void jobMayAskForACheckAndAddJobs() {
        JobScheduler scheduler(nullptr, [] { return kNow; });
        int outer = 0, added = 0;
        scheduler.add({{}, [&outer](qint64) { return qint64(outer == 0 ? 0 : -1); }, [&](qint64) {
            ++outer;
            for (int i = 0; i < 50; ++i) scheduler.add({{}, [](qint64) { return qint64(0); }, [&added](qint64) { ++added; }});
            scheduler.checkNow();
        }});
        scheduler.checkNow();
        QCOMPARE(outer, 1);
        QCOMPARE(added, 50);
    }
};

QTEST_GUILESS_MAIN(TestSchedule)
#include "tst_schedule.moc"
