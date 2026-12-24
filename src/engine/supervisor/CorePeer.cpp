// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/supervisor/CorePeer.h"

#include <QLocalSocket>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <sys/socket.h>
#ifdef Q_OS_MACOS
#include <sys/un.h>
#endif
#endif

namespace Engine {
    namespace {
        // 0: could not be told.
        qint64 pidBehind(const QLocalSocket &socket) {
            const qintptr descriptor = socket.socketDescriptor();
#if defined(Q_OS_WIN)
            ULONG pid = 0;
            return GetNamedPipeClientProcessId(reinterpret_cast<HANDLE>(descriptor), &pid) ? static_cast<qint64>(pid) : 0;
#elif defined(Q_OS_MACOS)
            pid_t pid = 0;
            socklen_t size = sizeof(pid);
            return getsockopt(static_cast<int>(descriptor), SOL_LOCAL, LOCAL_PEERPID, &pid, &size) == 0 ? pid : 0;
#elif defined(Q_OS_LINUX)
            ucred peer{};
            socklen_t size = sizeof(peer);
            return getsockopt(static_cast<int>(descriptor), SOL_SOCKET, SO_PEERCRED, &peer, &size) == 0 ? peer.pid : 0;
#else
#error "Who is at the other end of a local socket is not known for this system."
#endif
        }
    }

    bool IsConnectedTo(const QLocalSocket &socket, qint64 pid) {
        return pid > 0 && pidBehind(socket) == pid;
    }
}
