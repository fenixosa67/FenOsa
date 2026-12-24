// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QString>

#include <chrono>

class QThread;
class QWidget;

enum osType { unknown, Linux, Windows, Darwin };

constexpr osType getOS() {
#if defined(Q_OS_WIN)
    return Windows;
#elif defined(Q_OS_MACOS)
    return Darwin;
#elif defined(Q_OS_LINUX)
    return Linux;
#else
    return unknown;
#endif
}

inline const QString software_name = QStringLiteral("FenOsa");
inline const QString software_core_name = QStringLiteral("sing-box");

// Set by main() and the start of the program, before any other thread reads them.
inline QString dataFolder;       // the settings, the database and everything downloaded
inline qint64 appStartEpoch = 0; // seconds since 1970

inline QWidget *mainwindow = nullptr;
inline QThread *DS_cores = nullptr;  // owns the engine's process

// Never jumps when the computer's clock is changed.
inline qint64 MonotonicMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
