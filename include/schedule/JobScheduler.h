// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>
#include <vector>

namespace Fenosa::Schedule {
    struct Job {
        // Shown in the log when the job starts; empty = started silently.
        QString title;
        // Epoch seconds, negative = switched off. Asked at every check, so a changed setting needs no restart.
        std::function<qint64(qint64 now)> nextRunAt;
        // Runs on the scheduler's thread and must return quickly. Remembers `now` itself if its schedule needs it.
        std::function<void(qint64 now)> start;
    };

    // Background jobs of the program on one timer. Looks at the wall clock once a minute, so a job missed while the
    // computer slept or the program was closed starts at the next check.
    class JobScheduler final : public QObject {
        Q_OBJECT

    public:
        using Clock = std::function<qint64()>;

        // Without a clock the system one is used.
        explicit JobScheduler(QObject *parent = nullptr, Clock clock = {});

        void add(Job job);

        // The first check comes a little later, once the program has settled.
        void start();

        void checkNow();

    signals:
        void jobStarted(const QString &title);

    private:
        Clock m_clock;
        std::vector<Job> m_jobs;
        QTimer m_timer;
        bool m_checking = false;
    };
} // namespace Fenosa::Schedule
