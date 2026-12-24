// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QtGlobal>

#include <initializer_list>

// When a repeated job runs next. Times are epoch seconds; a mark is the moment the job last ran, 0 = never.
namespace Fenosa::Schedule {
    // The system clock may be corrected by a few seconds between two readings.
    inline constexpr qint64 kClockSlack = 60;

    // A mark from the future was made before the clock was set back, so it says nothing about the last run.
    constexpr qint64 trustedMark(qint64 mark, qint64 now) {
        return mark > 0 && mark <= now + kClockSlack ? mark : 0;
    }

    // One interval after the latest mark that can be trusted; 0 (due at once) when there is none.
    constexpr qint64 nextRun(std::initializer_list<qint64> marks, qint64 interval, qint64 now) {
        qint64 last = 0;
        for (const qint64 mark : marks) last = qMax(last, trustedMark(mark, now));
        return last > 0 ? last + interval : 0;
    }
} // namespace Fenosa::Schedule
