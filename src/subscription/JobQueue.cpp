// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/JobQueue.h"

#include "include/base/Threads.h"
#include "include/base/UserLog.h"

#include <QMutexLocker>

#include <exception>
#include <utility>

namespace Subscription {
    void JobQueue::add(const QList<Step> &steps) {
        QMutexLocker locker(&mutex);
        waiting.append(steps);
        if (std::exchange(working, true)) return;
        runOnNewThread([this] { work(); });
    }

    bool JobQueue::idle() {
        QMutexLocker locker(&mutex);
        return !working;
    }

    void JobQueue::work() {
        for (;;) {
            QList<Step> job;
            {
                QMutexLocker locker(&mutex);
                if (waiting.isEmpty()) {
                    working = false;
                    return;
                }
                job = waiting.takeFirst();
            }
            for (const auto &step : job) attempt(step);
        }
    }

    void JobQueue::attempt(const Step &step) {
        if (!step) return;
        try {
            step();
        } catch (const std::exception &problem) {
            LogForUser(QStringLiteral("Subscription task failed: %1").arg(QString::fromUtf8(problem.what())));
        } catch (...) {
            LogForUser(QStringLiteral("Subscription task failed."));
        }
    }
}
