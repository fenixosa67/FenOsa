// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/ServiceManager.hpp"

#include <algorithm>

namespace Sys::ServiceManager {
    namespace {
        // Said to FenOsa alone. A program that believes it is meant would answer in FenOsa's name.
        constexpr QLatin1StringView toldByManager[] = {
            QLatin1StringView("NOTIFY_SOCKET"), QLatin1StringView("WATCHDOG_USEC"), QLatin1StringView("WATCHDOG_PID"),
            QLatin1StringView("LISTEN_PID"), QLatin1StringView("LISTEN_FDS"), QLatin1StringView("LISTEN_FDNAMES"),
            QLatin1StringView("CREDENTIALS_DIRECTORY"),
        };
        constexpr QLatin1StringView ownPrefix("FENOSA_");
        constexpr QLatin1StringView readByCore[] = {
            QLatin1StringView("FENOSA_CORE_SOCKET"), QLatin1StringView("FENOSA_CORE_DEBUG"), QLatin1StringView("FENOSA_GUARD"),
        };

#ifdef Q_OS_WIN
        constexpr auto variableCase = Qt::CaseInsensitive;
#else
        constexpr auto variableCase = Qt::CaseSensitive;
#endif

        bool isForChildren(const QString &variable) {
            const auto isIt = [&variable](QLatin1StringView name) { return variable.compare(name, variableCase) == 0; };
            if (std::ranges::any_of(toldByManager, isIt)) return false;
            return !variable.startsWith(ownPrefix, variableCase) || std::ranges::any_of(readByCore, isIt);
        }
    }

    QProcessEnvironment ChildEnvironment(QProcessEnvironment env) {
        const auto variables = env.keys();
        for (const auto &variable : variables) {
            if (!isForChildren(variable)) env.remove(variable);
        }
        return env;
    }

#if !defined(Q_OS_LINUX) && !defined(Q_OS_WIN)
    // launchd wants to hear nothing.
    bool NotifyEnabled() { return false; }
    void NotifyReady(const QString &) {}
    void NotifyStatus(const QString &) {}
    void NotifyStopping(const QString &) {}
    void NotifyReloading(const QString &) {}
    void NotifyExtendTimeout(qint64) {}
    qint64 WatchdogUsec() { return 0; }
    void NotifyWatchdog() {}
#endif

#ifndef Q_OS_WIN
    void NotifyStartProgress() {}
    void NotifyStopped(int) {}
    bool RunningAsLocalSystem() { return false; }
    QString SystemDataDir(bool) { return {}; }
    bool SecureDataDir(const QString &, bool, QString *) { return true; }
    QString UsersCanWriteDataDir(const QString &) { return {}; }
    bool LocalClientIsAdmin(qintptr) { return true; }
    bool PipeServerTrusted(qintptr, QString *) { return true; }
#endif
}
