// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/sys/ServiceManager.hpp"

// Between the parts of ServiceManager on Windows.
namespace Sys::ServiceManager {
    // Any thread. The handler hears of it on the main thread, as soon as the event loop runs. The source is for the log.
    void requestStop(StopKind kind, const QString &source);

    // For the log. Empty: this process is no service.
    QString serviceDescription();
}
