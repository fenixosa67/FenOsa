// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QtGlobal>

#ifdef Q_OS_UNIX
#include <signal.h>

namespace Fenosa {
    struct StopSignal;
}

namespace Headless {
    class ExitDesk;

    // What SIGTERM, SIGINT and SIGHUP mean for a program without a window. The first two stop it. SIGHUP is the usual way to say
    // "read your settings again" to such a program, so it restarts it; but the system sends the same signal when the terminal
    // that the program was started in is closed, and that is a reason to stop. Main thread.
    class UnixSignals {
    public:
        // Before collect(): looks for a terminal while no signal can come in between. hadTerminal: of the process before us.
        UnixSignals(bool hadTerminal, qint64 parentPid);

        // Signals wait from here on. False: that is not possible, and then the program should not run.
        bool collect();
        // Just before the main loop.
        void handleWith(ExitDesk &exits);

        // ---- For a restart in place, after the main loop ----

        // From here on the system keeps the signals. Those that nobody has taken by then reach the next process.
        void hold();
        void release();
        // Judges what has come in since the main loop ended. True: the program is to stop and not to restart.
        bool wantStop(ExitDesk &exits) const;
        // There is, or was, a terminal, and SIGHUP is not ignored (as after nohup).
        [[nodiscard]] bool canHangUp() const;

        [[nodiscard]] static bool terminalOpens();
        // There was one, and it has been closed. Not the same as none.
        [[nodiscard]] static bool terminalIsGone();

    private:
        void judge(const Fenosa::StopSignal &signal, ExitDesk &exits) const;
        void judgeHangup(const Fenosa::StopSignal &signal, ExitDesk &exits) const;

        bool m_hadTerminal;
        bool m_parentPassesHangup;
        sigset_t m_before{};
    };
} // namespace Headless
#endif
