// FenOsa · 2026-12-22 · GPL-3.0
#include "include/schedule/JobScheduler.h"

#include <QDateTime>
#include <QScopedValueRollback>

#include <chrono>
#include <utility>

namespace Fenosa::Schedule {
    using namespace std::chrono_literals;

    namespace {
        constexpr auto kFirstCheck = 10s;
        constexpr auto kCheckEvery = 60s;
    } // namespace

    JobScheduler::JobScheduler(QObject *parent, Clock clock)
        : QObject(parent), m_clock(clock ? std::move(clock) : Clock(&QDateTime::currentSecsSinceEpoch)) {
        connect(&m_timer, &QTimer::timeout, this, [this] {
            m_timer.setInterval(kCheckEvery);
            checkNow();
        });
    }

    void JobScheduler::add(Job job) {
        Q_ASSERT(job.nextRunAt && job.start);
        m_jobs.push_back(std::move(job));
    }

    void JobScheduler::start() {
        m_timer.start(kFirstCheck);
    }

    void JobScheduler::checkNow() {
        // A job may spin an event loop or save settings, and both can ask for another check.
        if (m_checking) return;
        const QScopedValueRollback checking(m_checking, true);
        // By index and on a copy: a job may add another one.
        for (std::size_t i = 0; i < m_jobs.size(); ++i) {
            const Job job = m_jobs[i];
            const qint64 now = m_clock();
            const qint64 at = job.nextRunAt(now);
            if (at < 0 || at > now) continue;
            if (!job.title.isEmpty()) emit jobStarted(job.title);
            job.start(now);
        }
    }
} // namespace Fenosa::Schedule
