// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/RestartMode.h"

#include "include/sys/ProcessName.hpp"
#include "include/sys/ServiceManager.hpp"

namespace Headless {
    namespace {
        RestartChoice leaveItToOthers(const QString &why) {
            return {RestartMode::Exit, why};
        }

        RestartChoice startAgain(const QString &why) {
            return {RestartMode::Exec, why};
        }

#ifdef Q_OS_WIN
        RestartChoice fittingRestart(const QProcessEnvironment &, qint64) {
            if (Sys::ServiceManager::IsService()) return leaveItToOthers(QStringLiteral("Windows service"));
            return startAgain(QStringLiteral("not a Windows service; a new FenOsa process starts"));
        }
#else
        RestartChoice fittingRestart(const QProcessEnvironment &env, qint64 parentPid) {
            // The shell that started the first of us may have ended since, so the parent proves nothing any more.
            if (env.value(QLatin1String(kRestartedInPlace)) == QLatin1String("exec")) {
                return startAgain(QStringLiteral("inherited from the previous image"));
            }
            // 0: we are the first process of a container ourselves.
            if (parentPid <= 1) return leaveItToOthers(QStringLiteral("parent is PID 1 (system manager, container init) or we are PID 1"));
            const auto parent = Sys::ProcessName(parentPid);
            // The variable alone does not count: some terminals run as a unit, and their shells pass it on.
            if (parent == QLatin1String("systemd") && !env.value(QStringLiteral("INVOCATION_ID")).isEmpty()) {
                return leaveItToOthers(QStringLiteral("systemd user manager"));
            }
            return startAgain(QStringLiteral("launched by ") + (parent.isEmpty() ? QStringLiteral("PID %1").arg(parentPid) : parent));
        }
#endif
    } // namespace

    QString nameOf(RestartMode mode) {
        switch (mode) {
            case RestartMode::Exit:
                return QStringLiteral("exit");
            case RestartMode::Exec:
                return QStringLiteral("exec");
            case RestartMode::Auto:
                break;
        }
        return QStringLiteral("auto");
    }

    RestartChoice chooseRestart(RestartMode wanted, const QProcessEnvironment &env, qint64 parentPid) {
#ifdef Q_OS_WIN
        // Windows would not know the new process as the service.
        if (wanted == RestartMode::Exec && Sys::ServiceManager::IsService()) {
            return leaveItToOthers(QStringLiteral("a Windows service always exits; its recovery actions start it again"));
        }
#endif
        if (wanted != RestartMode::Auto) return {wanted, QStringLiteral("requested")};
        if (!env.value(QStringLiteral("NOTIFY_SOCKET")).isEmpty()) return leaveItToOthers(QStringLiteral("systemd notify socket"));
        return fittingRestart(env, parentPid);
    }
} // namespace Headless
