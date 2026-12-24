// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/RestartMode.h"
#include "include/engine/headless/preflight/Checks.h"

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

namespace Headless::Preflight {
    namespace {
        constexpr double usecInSecond = 1e6;

        qint64 parentOfThisProcess() {
#ifdef Q_OS_UNIX
            return ::getppid();
#else
            return 0; // Windows does not need it to decide
#endif
        }

        QString watchdogText(const QProcessEnvironment &env) {
            bool isNumber = false;
            const auto usec = env.value(QStringLiteral("WATCHDOG_USEC")).toLongLong(&isNumber);
            if (!isNumber || usec <= 0) return {};
            const auto text = QStringLiteral("watchdog every %1 s").arg(QString::number(double(usec) / usecInSecond));
            const auto pid = env.value(QStringLiteral("WATCHDOG_PID"));
            return pid.isEmpty() ? text : text + QStringLiteral(" for PID ") + pid;
        }

        // What in the environment speaks for a manager of services.
        QStringList tracesOfManager(const QProcessEnvironment &env) {
            QStringList traces;
            if (!env.value(QStringLiteral("NOTIFY_SOCKET")).isEmpty()) {
#ifdef Q_OS_LINUX
                traces << QStringLiteral("systemd notify socket (READY, STATUS and STOPPING are sent: Type=notify works)");
#else
                traces << QStringLiteral("NOTIFY_SOCKET is set, but only Linux uses it");
#endif
            }
            if (const auto watchdog = watchdogText(env); !watchdog.isEmpty()) traces << watchdog;
            if (!env.value(QStringLiteral("INVOCATION_ID")).isEmpty()) {
                traces << QStringLiteral("INVOCATION_ID is set (a systemd unit, or a process one started)");
            }
            return traces;
        }

        QString restartText(RestartMode mode) {
            if (mode != RestartMode::Exec) return QStringLiteral("exits with 75 for the service manager to start FenOsa again");
#ifdef Q_OS_WIN
            return QStringLiteral("starts FenOsa again as a new process, which waits for this one to exit");
#else
            return QStringLiteral("re-executes FenOsa in place");
#endif
        }
    } // namespace

    void checkSupervisor(Survey &survey) {
        const auto &subject = survey.subject;
        auto traces = tracesOfManager(subject.env);
        auto restart = chooseRestart(subject.options.restart, subject.env, parentOfThisProcess());
#ifdef Q_OS_WIN
        // This process is no service even when the options are those of one.
        if (subject.options.service) {
            traces << QStringLiteral("the Windows SCM (--service: start progress, RUNNING and the exit code are reported)");
            restart = {RestartMode::Exit, QStringLiteral("--service: the service's recovery actions start FenOsa again (sc failure, sc failureflag 1)")};
        }
        const auto nothingFound = QStringLiteral("none (FenOsa --headless --service runs under the Windows SCM, where a restart request exits "
                                                 "with 75 for the service's recovery actions)");
#else
        const auto nothingFound = QStringLiteral("no service manager detected");
#endif
        if (traces.isEmpty()) traces << nothingFound;
        survey.report.add({Verdict::Info,
                           QStringLiteral("supervisor: %1; a restart request %2 (restart mode %3: %4)")
                               .arg(traces.join(QStringLiteral(", ")), restartText(restart.mode), nameOf(restart.mode), restart.why),
                           {}});
    }
} // namespace Headless::Preflight
