// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/connection/OrderedWork.h"

#include <QCoreApplication>
#include <QSemaphore>
#include <QThread>

#include <memory>

namespace Engine::OrderedWork {
    void Post(const std::function<void()> &work) {
        // Both live until the process ends: work can still be under way while everything else is taken apart.
        static QObject *const runner = [] {
            auto *thread = new QThread;
            auto *object = new QObject;
            object->moveToThread(thread);
            thread->start();
            return object;
        }();
        QMetaObject::invokeMethod(runner, work, Qt::QueuedConnection);
    }

    void OnMainThread(const std::function<void()> &piece) {
        auto *app = QCoreApplication::instance();
        if (app == nullptr) return;
        const auto done = std::make_shared<QSemaphore>();
        QMetaObject::invokeMethod(app, [piece, done] {
            piece();
            done->release();
        }, Qt::QueuedConnection);
        done->acquire();
    }
}
