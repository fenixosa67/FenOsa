// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/sys/windows/Handles.h"

#include <QString>

#include <accctrl.h>

#include <vector>

// Whose a file, a pipe or a process is, and who may change it. Accounts are compared by the texts of their SIDs, which are unique.
// Only for .cpp files.
namespace Sys::Trust {
    inline constexpr QLatin1StringView kSystem{"S-1-5-18"};
    inline constexpr QLatin1StringView kAdministrators{"S-1-5-32-544"};

    // All rights with which somebody could change a folder, what is in it, or its rights.
    inline constexpr ACCESS_MASK kChangeFolder = FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES
        | FILE_DELETE_CHILD | DELETE | WRITE_DAC | WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL;

    // Empty for something that is no SID.
    QString sidText(PSID sid);
    // For messages: never empty.
    QString shownSid(const QString &sid);

    // Empty when Windows does not tell.
    std::vector<BYTE> aboutToken(HANDLE token, TOKEN_INFORMATION_CLASS what);
    QString userOf(HANDLE token);

    // Windows itself, its administrators, or the account of this process.
    bool isTrusted(const QString &sid);
    // Whether the list gives none of the rights to anybody else. No list at all gives everybody everything.
    bool isClosedToOthers(PACL list, ACCESS_MASK rights);

    // Who owns an open object and what its access list allows. The list is null when there is none, or when it was not asked for.
    struct Rights {
        QString owner;
        PACL list = nullptr;
        Win::Local<void> memory;
    };
    // `what`: OWNER_SECURITY_INFORMATION, DACL_SECURITY_INFORMATION or both. Returns the error code of Windows.
    DWORD readRights(HANDLE object, SE_OBJECT_TYPE type, SECURITY_INFORMATION what, Rights &rights);

    // "Access is denied. (error 5)"
    QString errorText(DWORD code);
}
