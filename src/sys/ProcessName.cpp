// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/ProcessName.hpp"

#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>

#ifdef Q_OS_WIN
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <libproc.h>
#endif

QString Sys::ProcessName(qint64 pid) {
    if (pid <= 0) return {};
#if defined(Q_OS_WIN)
    const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (process == nullptr) return {};
    const auto close = qScopeGuard([process] { CloseHandle(process); });
    // A process that has ended stays known as long as somebody holds a handle to it.
    DWORD code = 0;
    if (GetExitCodeProcess(process, &code) && code != STILL_ACTIVE) return {};
    wchar_t path[32'768];
    DWORD length = std::size(path);
    if (!QueryFullProcessImageNameW(process, 0, path, &length)) return {};
    return QFileInfo(QString::fromWCharArray(path, length)).fileName();
#elif defined(Q_OS_LINUX)
    QFile name(QStringLiteral("/proc/%1/comm").arg(pid));
    return name.open(QIODevice::ReadOnly) ? QString::fromUtf8(name.readAll()).trimmed() : QString();
#elif defined(Q_OS_MACOS)
    char name[2 * MAXCOMLEN + 1] = {};
    proc_name(int(pid), name, sizeof(name));
    return QString::fromUtf8(name).trimmed();
#else
    return {};
#endif
}
