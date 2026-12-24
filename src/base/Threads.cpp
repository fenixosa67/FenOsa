// FenOsa · 2026-12-22 · GPL-3.0
#include "include/base/Threads.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QThread>
#include <QTimer>

namespace {
    void send(const std::function<void()> &work, QThread *thread, bool wait) {
        if (thread->isFinished()) return; // nobody would ever run it
        // Created here and moved, so work for a thread that has not started yet waits in its queue.
        auto *courier = new QObject;
        courier->moveToThread(thread);
        const auto deliver = [courier](const std::function<void()> &task) {
            QMetaObject::invokeMethod(courier, [courier, task] {
                courier->deleteLater();
                task();
            }, Qt::QueuedConnection);
        };
        if (!wait) {
            deliver(work);
            return;
        }
        QEventLoop loop;
        deliver([&loop, &work] {
            work();
            QMetaObject::invokeMethod(&loop, &QEventLoop::quit, Qt::QueuedConnection);
        });
        loop.exec();
    }
}

void runOnUiThread(const std::function<void()> &work, bool wait) {
    const auto *app = QCoreApplication::instance();
    if (app == nullptr) return;
    if (app->thread() == QThread::currentThread()) {
        work();
    } else {
        send(work, app->thread(), wait);
    }
}

void runOnThread(const std::function<void()> &work, QObject *target, bool wait) {
    auto *thread = qobject_cast<QThread *>(target);
    send(work, thread != nullptr ? thread : target->thread(), wait);
}

void runOnNewThread(const std::function<void()> &work) {
    auto *thread = QThread::create(work);
    // The caller's thread may end first, and then nobody would delete this one.
    if (const auto *app = QCoreApplication::instance()) thread->moveToThread(app->thread());
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void setTimeout(const std::function<void()> &work, QObject *owner, int milliseconds) {
    QTimer::singleShot(milliseconds, owner, work);
}
