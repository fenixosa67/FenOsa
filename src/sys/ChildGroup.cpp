// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/ChildGroup.h"

#include <QProcess>

#include <atomic>

#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

namespace Sys::ChildGroup {
    namespace {
        std::atomic<bool> usesChildGroups = false;
    }

    void Use() { usesChildGroups = true; }

    void Prepare([[maybe_unused]] QProcess *process) {
        if (!usesChildGroups) return;
#if defined(Q_OS_UNIX)
        // Runs between fork and exec, where little else would be allowed.
        process->setChildProcessModifier([] { ::setpgid(0, 0); });
#elif defined(Q_OS_WIN)
        // Qt leaves the window out only as long as FenOsa has no console itself.
        process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *arguments) {
            constexpr unsigned long createNewProcessGroup = 0x00000200; // as in winbase.h
            constexpr unsigned long createNoWindow = 0x08000000;
            arguments->flags |= createNewProcessGroup | createNoWindow;
        });
#endif
    }

    void Kill([[maybe_unused]] QProcess *process) {
#ifdef Q_OS_UNIX
        // The number of a group is not given to another one as long as somebody is left in it.
        if (const auto pid = static_cast<pid_t>(process->processId()); usesChildGroups && pid > 0) ::kill(-pid, SIGKILL);
#endif
    }
}
