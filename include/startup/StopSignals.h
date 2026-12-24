// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QtTypes>

#include <functional>

namespace Fenosa {
    // A request of the system to end the program, or, for SIGHUP, to restart it.
    struct StopSignal {
        int number = 0;
        // Who sent a SIGHUP: the program that started us, or somebody of the terminal session we were started in, its shell or
        // the system itself. Both tell a closed terminal from a request to restart.
        bool fromParent = false;
        bool fromSession = false;
    };

#ifdef Q_OS_UNIX
    // Next to nothing may be done while a signal is handled, so each is written into a pipe and read by the main loop.
    namespace StopSignals {
        struct Options {
            bool hangup = false; // SIGHUP too, not only SIGTERM and SIGINT
            bool respectIgnored = false; // nohup and shells start programs with SIGHUP or SIGINT ignored; leave them so
        };

        // Signals wait from here on until somebody listens. False: there is no pipe, and the fallback, if any, handles them.
        bool collect(const Options &options, void (*fallback)(int) = nullptr);

        // Main thread, after collect().
        void onFirst(std::function<void()> stop);
        void onEach(std::function<void(const StopSignal &)> handle);

        // The ones nobody has read yet. For when the main loop has ended.
        QList<StopSignal> take();
    } // namespace StopSignals
#endif
} // namespace Fenosa
