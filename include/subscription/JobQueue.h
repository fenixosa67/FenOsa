// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QMutex>

#include <functional>

namespace Subscription {
    // Runs jobs one after another away from the interface thread. A thread exists only while there is work.
    class JobQueue {
    public:
        using Step = std::function<void()>;

        // The steps of one job. A step that throws is reported to the log and does not stop the ones after it.
        void add(const QList<Step> &steps);

        [[nodiscard]] bool idle();

        static void attempt(const Step &step);

    private:
        void work();

        QMutex mutex;
        QList<QList<Step>> waiting;
        bool working = false;
    };
}
