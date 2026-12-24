// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/StartAgain.h"

#include "include/base/Log.h"
#include "include/engine/app/ExitCodes.h"
#include "include/engine/headless/ExitDesk.h"

#ifdef Q_OS_WIN
#include <QCoreApplication>
#include <QProcess>
#else
#include "include/engine/EngineHost.h"
#include "include/engine/headless/Predecessor.h"
#include "include/engine/headless/UnixSignals.h"
#include "include/engine/supervisor/CoreSupervisor.h"
#include "include/startup/FolderLock.h"
#include "include/sys/ServiceManager.hpp"

#include <QFile>
#include <QThread>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#include <unistd.h>

extern char **environ; // macOS declares it nowhere
#endif

namespace Headless {
#ifdef Q_OS_WIN
    Invocation::Invocation(int, const char *const *) : folder(QDir::current()) {}

    int startAgain(const Invocation &start, ExitDesk &exits) {
        const auto program = QDir::toNativeSeparators(start.program);
        // See Fenosa::PreviousCopy.
        const auto waitForUs = QStringLiteral("-wait_pid=%1").arg(QCoreApplication::applicationPid());
        qint64 pid = 0;
        if (QProcess::startDetached(start.program, start.arguments + QStringList{waitForUs}, start.folder.absolutePath(), &pid)) {
            LOG_INFO(QStringLiteral("restarting: started %1 as PID %2").arg(program, QString::number(pid)));
            return Engine::ExitCode::Ok;
        }
        const auto why = QStringLiteral("%1 could not be started").arg(program);
        LOG_ERROR(QStringLiteral("restart failed: %1; exiting with 75 instead").arg(why));
        exits.noteFailedRestart(why);
        return Engine::ExitCode::Restart;
    }
#else
    Invocation::Invocation(int argc, const char *const *argv) : parentPid(::getppid()), folder(QDir::current()), words(argv, argv + argc) {}

    namespace {
        // The core has been killed. It is gone as soon as its thread has noticed.
        constexpr std::chrono::milliseconds coreLook{100};
        constexpr int coreLooksPerSecond = 10;
        constexpr int coreSeconds = 10;

        QString systemError(int number) {
            return QString::fromLocal8Bit(std::strerror(number));
        }

        // The main loop, which has fed the watchdog, is over, and a unit that is reloading is still watched.
        void feedWatchdogByHand() {
            if (Sys::ServiceManager::WatchdogUsec() > 0) Sys::ServiceManager::NotifyWatchdog();
        }

        class RestartInPlace {
        public:
            RestartInPlace(const Invocation &start, UnixSignals &stops, ExitDesk &exits) : m_start(start), m_stops(stops), m_exits(exits) {}

            // Each returns false when there will be no restart. The reason has been logged.
            bool waitForCore();
            bool returnToFolder();
            bool nobodyWantsStop() { return !m_stops.wantStop(m_exits); }
            void replaceProcess(const LastWords &lastWords);

            [[nodiscard]] int exitCode();

        private:
            bool refuse(const QString &why);

            const Invocation &m_start;
            UnixSignals &m_stops;
            ExitDesk &m_exits;
        };

        bool RestartInPlace::refuse(const QString &why) {
            LOG_ERROR(QStringLiteral("exec restart refused: %1; exiting with 75 instead").arg(why));
            m_exits.noteFailedRestart(why);
            return false;
        }

        // It serves whoever has the number of the process that started it, and that would be the new program.
        bool RestartInPlace::waitForCore() {
            const auto *engine = Engine::host();
            if (engine == nullptr) return true;
            for (int looks = 0;; ++looks) {
                if (looks > 0 && looks % coreLooksPerSecond == 0) feedWatchdogByHand();
                const qint64 pid = engine->supervisor()->corePid();
                if (pid <= 0) return true;
                if (looks == coreSeconds * coreLooksPerSecond) {
                    return refuse(QStringLiteral("the core (PID %1) is still running %2 s after it was killed").arg(pid).arg(coreSeconds));
                }
                if (!nobodyWantsStop()) return false;
                QThread::sleep(coreLook);
            }
        }

        bool RestartInPlace::returnToFolder() {
            const auto folder = m_start.folder.absolutePath();
            if (::chdir(QFile::encodeName(folder).constData()) == 0) return true;
            return refuse(QStringLiteral("cannot return to the launch directory %1: %2").arg(folder, systemError(errno)));
        }

        void RestartInPlace::replaceProcess(const LastWords &lastWords) {
            std::vector<char *> arguments;
            for (const auto &word : m_start.words) arguments.push_back(const_cast<char *>(word.constData()));
            arguments.push_back(nullptr);
            // A list of our own: other threads may still be reading the real environment.
            const auto extra = lastWords.variables();
            std::vector<char *> variables;
            for (char **entry = environ; entry != nullptr && *entry != nullptr; ++entry) variables.push_back(*entry);
            for (const auto &variable : extra) variables.push_back(const_cast<char *>(variable.constData()));
            variables.push_back(nullptr);

            feedWatchdogByHand();
            ::execve(QFile::encodeName(m_start.program).constData(), arguments.data(), variables.data());

            const auto why = systemError(errno);
            LOG_ERROR(QStringLiteral("exec restart failed: %1: %2; exiting with 75 instead").arg(m_start.program, why));
            m_exits.noteFailedRestart(QStringLiteral("%1 could not be executed: %2").arg(m_start.program, why));
        }

        int RestartInPlace::exitCode() {
            // Those that the system has kept come in now.
            m_stops.release();
            m_stops.wantStop(m_exits);
            return m_exits.codeOr(Engine::ExitCode::Restart);
        }
    } // namespace

    int startAgain(const Invocation &start, const LastWords &lastWords, UnixSignals &stops, ExitDesk &exits, Fenosa::FolderLock &lock) {
        RestartInPlace restart(start, stops, exits);
        stops.hold();
        // One that is gone already, because the shell has ended long ago, cannot be closed during the restart.
        const bool watchTerminal = lastWords.hadTerminal && UnixSignals::terminalOpens();
        feedWatchdogByHand();
        if (!restart.waitForCore() || !restart.returnToFolder()) return restart.exitCode();
        lock.release();
        LOG_INFO(QStringLiteral("restarting in place: %1").arg(start.program));
        std::fflush(stdout);
        std::fflush(stderr);
        // Another thread may have caught a signal since.
        if (!restart.nobodyWantsStop()) return restart.exitCode();
        // The SIGHUP for this may still be on its way to a thread that is about to end.
        if (watchTerminal && UnixSignals::terminalIsGone()) {
            exits.request(Engine::ExitCode::Ok, QStringLiteral("the terminal hung up during the restart"));
            return restart.exitCode();
        }
        restart.replaceProcess(lastWords);
        return restart.exitCode();
    }
#endif
} // namespace Headless
