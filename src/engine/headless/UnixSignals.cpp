// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/UnixSignals.h"

#ifdef Q_OS_UNIX
#include "include/base/Log.h"
#include "include/engine/app/ExitCodes.h"
#include "include/engine/headless/ExitDesk.h"
#include "include/startup/StopSignals.h"
#include "include/sys/ProcessName.hpp"

#include <QStringList>

#include <cerrno>

#include <fcntl.h>
#include <unistd.h>

namespace Headless {
    namespace {
        sigset_t stopSignals() {
            sigset_t set;
            sigemptyset(&set);
            for (const int number : {SIGTERM, SIGINT, SIGHUP}) sigaddset(&set, number);
            return set;
        }

        // 0, or the errno.
        int tryTerminal() {
            const int terminal = ::open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC);
            if (terminal < 0) return errno;
            ::close(terminal);
            return 0;
        }

        // These run the program in a terminal of their own and pass on that the real one was closed. Ours can still be opened then.
        bool passesHangup(const QString &program) {
            return QStringList{QStringLiteral("sudo"), QStringLiteral("su"), QStringLiteral("doas"), QStringLiteral("run0"), QStringLiteral("script")}
                .contains(program);
        }
    } // namespace

    bool UnixSignals::terminalOpens() {
        return tryTerminal() == 0;
    }

    bool UnixSignals::terminalIsGone() {
        const int error = tryTerminal();
        return error == ENXIO || error == EIO;
    }

    UnixSignals::UnixSignals(bool hadTerminal, qint64 parentPid)
        : m_hadTerminal(terminalOpens() || hadTerminal), m_parentPassesHangup(passesHangup(Sys::ProcessName(parentPid))) {}

    bool UnixSignals::collect() {
        // Without a fallback: the end of this program is too much work for a signal handler.
        if (!Fenosa::StopSignals::collect({.hangup = true, .respectIgnored = true})) return false;
        // The process before us holds them, and one may be waiting.
        const auto stops = stopSignals();
        pthread_sigmask(SIG_UNBLOCK, &stops, nullptr);
        return true;
    }

    void UnixSignals::handleWith(ExitDesk &exits) {
        Fenosa::StopSignals::onEach([this, &exits](const Fenosa::StopSignal &signal) { judge(signal, exits); });
    }

    void UnixSignals::judge(const Fenosa::StopSignal &signal, ExitDesk &exits) const {
        switch (signal.number) {
            case SIGHUP:
                return judgeHangup(signal, exits);
            case SIGTERM:
                return exits.stop(QStringLiteral("SIGTERM"));
            case SIGINT:
                return exits.stop(QStringLiteral("SIGINT"));
            default:
                LOG_DEBUG(QStringLiteral("Signal %1 ignored.").arg(signal.number));
        }
    }

    void UnixSignals::judgeHangup(const Fenosa::StopSignal &signal, ExitDesk &exits) const {
        // On the way out it can still turn a restart into a stop. It is never the second signal that kills the core.
        const bool matters = !exits.leaving() || exits.restarting();
        const bool passedOn = signal.fromParent && m_parentPassesHangup;
        const auto closed = [&] { return (signal.fromSession || signal.fromParent) && terminalIsGone(); };
        if (matters && m_hadTerminal && (passedOn || closed())) {
            exits.request(Engine::ExitCode::Ok, QStringLiteral("SIGHUP (the terminal hung up)"));
        } else if (exits.leaving()) {
            LOG_INFO(QStringLiteral("SIGHUP ignored: already exiting."));
        } else {
            exits.request(Engine::ExitCode::Restart, QStringLiteral("SIGHUP"));
        }
    }

    // ---- For a restart in place ----

    void UnixSignals::hold() {
        const auto stops = stopSignals();
        pthread_sigmask(SIG_SETMASK, &stops, &m_before);
    }

    void UnixSignals::release() {
        pthread_sigmask(SIG_SETMASK, &m_before, nullptr);
    }

    bool UnixSignals::wantStop(ExitDesk &exits) const {
        const auto stopped = [&] { return exits.codeOr(Engine::ExitCode::Restart) != Engine::ExitCode::Restart; };
        for (const auto &signal : Fenosa::StopSignals::take()) {
            if (stopped()) break;
            judge(signal, exits);
        }
        return stopped();
    }

    bool UnixSignals::canHangUp() const {
        struct sigaction now{};
        if (!m_hadTerminal || ::sigaction(SIGHUP, nullptr, &now) != 0) return false;
        return (now.sa_flags & SA_SIGINFO) != 0 || (now.sa_handler != SIG_IGN && now.sa_handler != SIG_DFL);
    }
} // namespace Headless
#endif
