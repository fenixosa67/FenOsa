// FenOsa · 2026-12-23 · GPL-3.0
#include "include/startup/PreviousCopy.h"

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#endif

namespace Fenosa {
    PreviousCopy::PreviousCopy(QStringList &arguments) {
        const auto option = QStringLiteral("-wait_pid=");
        arguments.removeIf([&](const QString &argument) {
            if (!argument.startsWith(option)) return false;
            m_pid = argument.sliced(option.size()).toLongLong();
            return true;
        });
#ifdef Q_OS_WIN
        if (m_pid > 0) m_process = OpenProcess(SYNCHRONIZE, FALSE, DWORD(m_pid));
        if (m_process != nullptr) WaitForSingleObject(m_process, 30'000);
#endif
    }

    PreviousCopy::~PreviousCopy() {
#ifdef Q_OS_WIN
        if (m_process != nullptr) CloseHandle(m_process);
#endif
    }

    bool PreviousCopy::running() const {
        if (m_pid <= 0) return false;
#ifdef Q_OS_WIN
        return m_process != nullptr && WaitForSingleObject(m_process, 0) == WAIT_TIMEOUT;
#else
        // Refused, for want of rights, still means that there is somebody.
        return ::kill(pid_t(m_pid), 0) == 0 || errno != ESRCH;
#endif
    }
} // namespace Fenosa
