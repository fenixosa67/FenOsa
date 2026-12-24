// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/base/Log.h"

#include <QCoreApplication>
#include <QString>
#include <QThread>

#include <atomic>

namespace Engine {
    // Notes in the log, once for each function, that it was called on another thread than the main one.
    inline void WarnIfNotOnMainThread(const char *function, std::atomic_flag &isNoted) {
        const auto *app = QCoreApplication::instance();
        if (app == nullptr || app->thread() == QThread::currentThread() || isNoted.test_and_set()) return;
        LOG_WARN(QStringLiteral("THREAD-AFFINITY %1 called off the main thread").arg(QString::fromLatin1(function)));
    }
}

#define ENGINE_CHECK_MAIN_THREAD()                                 \
    do {                                                           \
        static std::atomic_flag isNoted;                           \
        ::Engine::WarnIfNotOnMainThread(Q_FUNC_INFO, isNoted);     \
    } while (false)
