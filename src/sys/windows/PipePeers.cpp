// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/ServiceManager.hpp"

#include "include/sys/windows/Account.h"
#include "include/sys/windows/Handles.h"
#include "include/sys/windows/Trust.h"

#include <utility>

// Who is at the other end of a local socket, which is a named pipe on Windows.
namespace Sys::ServiceManager {
    namespace {
        // Whoever has one of these can answer under the name of the pipe, or take the right to.
        constexpr ACCESS_MASK servePipe = FILE_CREATE_PIPE_INSTANCE | WRITE_DAC | WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL;

        // The numbers of ended processes are given out again, so this has to follow right after the connection.
        struct Peer {
            Win::Handle token;
            DWORD error = ERROR_SUCCESS;
        };

        Peer openPeer(ULONG pid, DWORD access) {
            Peer peer;
            const Win::Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
            if (!process || !OpenProcessToken(process.get(), access, peer.token.fill())) peer.error = GetLastError();
            return peer;
        }

        // Administrators without elevation do not count: their tokens have the group only to forbid.
        bool isAdministrator(HANDLE token) {
            Win::Handle copy;
            // The check works only with this kind of token.
            if (!DuplicateToken(token, SecurityIdentification, copy.fill())) return false;
            alignas(DWORD) BYTE administrators[SECURITY_MAX_SID_SIZE];
            DWORD size = sizeof(administrators);
            BOOL isMember = FALSE;
            return CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, administrators, &size)
                && CheckTokenMembership(copy.get(), administrators, &isMember) && isMember;
        }

        // Of the process that serves the pipe Windows tells nothing. Returns what speaks against it.
        QString judgeHidden(const QString &server, bool closedToOthers) {
            // To an administrator the service of FenOsa would not be hidden.
            if (RunningAsLocalSystem() || SelfElevated()) {
                return server + QStringLiteral(" cannot be inspected even by an elevated caller, unlike a FenOsa service");
            }
            // For anybody else that is usual, as long as nobody else can have made this pipe.
            return closedToOthers ? QString() : server + QStringLiteral(" cannot be inspected, and the pipe lets other users serve it");
        }

        // Returns what speaks against the server of the pipe.
        QString judgeServer(HANDLE pipe) {
            if (pipe == nullptr || pipe == INVALID_HANDLE_VALUE) return QStringLiteral("the pipe is not connected");
            if (Account::sid().isEmpty()) return QStringLiteral("this process's account could not be read");

            Trust::Rights rights;
            if (const DWORD error = Trust::readRights(pipe, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, rights);
                error != ERROR_SUCCESS) {
                return QStringLiteral("the pipe's owner could not be read: %1").arg(Trust::errorText(error));
            }
            if (!Trust::isTrusted(rights.owner)) {
                return QStringLiteral("the pipe belongs to %1, not this user or SYSTEM").arg(Trust::shownSid(rights.owner));
            }

            // All pipes of one name have the owner of the first one. So this one can still be served by somebody else.
            ULONG pid = 0;
            if (!GetNamedPipeServerProcessId(pipe, &pid) || pid == 0) {
                return QStringLiteral("the pipe's server process is unknown: %1").arg(Trust::errorText(GetLastError()));
            }
            const QString server = QStringLiteral("PID %1 serving the pipe").arg(pid);
            const Peer peer = openPeer(pid, TOKEN_QUERY);
            if (peer.error == ERROR_ACCESS_DENIED) return judgeHidden(server, Trust::isClosedToOthers(rights.list, servePipe));
            if (peer.error != ERROR_SUCCESS) return QStringLiteral("%1 cannot be inspected: %2").arg(server, Trust::errorText(peer.error));
            const QString user = Trust::userOf(peer.token.get());
            if (user.isEmpty()) return QStringLiteral("the account of %1 could not be read").arg(server);
            if (user == Account::sid() || user == Trust::kSystem) return {};
            return QStringLiteral("%1 runs as %2, not this user or SYSTEM").arg(server, user);
        }
    }

    bool SelfElevated() {
        return Account::elevated();
    }

    bool LocalClientIsAdmin(qintptr descriptor) {
        const auto pipe = reinterpret_cast<HANDLE>(descriptor);
        if (pipe == nullptr || pipe == INVALID_HANDLE_VALUE) return false;
        ULONG pid = 0;
        if (!GetNamedPipeClientProcessId(pipe, &pid) || pid == 0) return false;
        const Peer peer = openPeer(pid, TOKEN_QUERY | TOKEN_DUPLICATE);
        if (peer.error != ERROR_SUCCESS) return false;
        return Trust::userOf(peer.token.get()) == Trust::kSystem || isAdministrator(peer.token.get());
    }

    bool PipeServerTrusted(qintptr descriptor, QString *why) {
        const auto objection = judgeServer(reinterpret_cast<HANDLE>(descriptor));
        if (!objection.isEmpty() && why != nullptr) *why = objection;
        return objection.isEmpty();
    }
}
