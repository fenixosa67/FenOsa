// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QProcessEnvironment>
#include <QString>

namespace Headless {
    // What a request to restart does. Exit: the program ends with code 75, and whoever started it starts it again. Exec: it
    // starts itself again. Auto: whichever of the two fits.
    enum class RestartMode { Auto, Exit, Exec };

    QString nameOf(RestartMode mode);

    struct RestartChoice {
        RestartMode mode; // never Auto
        QString why;
    };

    // The parent is the process that has started this one.
    RestartChoice chooseRestart(RestartMode wanted, const QProcessEnvironment &env, qint64 parentPid);

    // Our own mark in the environment of a program that has started itself again: it does so the next time, too.
    inline constexpr char kRestartedInPlace[] = "FENOSA_RESTART_INHERITED";
} // namespace Headless
