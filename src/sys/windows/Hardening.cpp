// FenOsa · 2026-12-22 · GPL-3.0
#include "include/sys/windows/Hardening.h"

#include <QDir>

#include <windows.h>

#include <aclapi.h>
#include <sddl.h>

#include <memory>
#include <vector>

namespace Sys::Hardening {
    void restrictDllSearch() {
        SetDllDirectoryW(L"");
        SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        PROCESS_MITIGATION_IMAGE_LOAD_POLICY images{};
        images.NoLowMandatoryLabelImages = 1;
        images.PreferSystem32Images = 1;
        SetProcessMitigationPolicy(ProcessImageLoadPolicy, &images, sizeof images);
    }

    namespace {
        struct LocalDeleter {
            void operator()(void *p) const { LocalFree(p); }
        };

        QString lastError(DWORD code) { return QStringLiteral("Windows error %1").arg(code); }

        // The user's own SID, also when the program runs elevated.
        QString userSid() {
            HANDLE token = nullptr;
            if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
            DWORD size = 0;
            GetTokenInformation(token, TokenUser, nullptr, 0, &size);
            std::vector<BYTE> data(size);
            QString sid;
            if (GetTokenInformation(token, TokenUser, data.data(), size, &size)) {
                LPWSTR text = nullptr;
                if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER *>(data.data())->User.Sid, &text)) {
                    sid = QString::fromWCharArray(text);
                    LocalFree(text);
                }
            }
            CloseHandle(token);
            return sid;
        }
    }

    QString closeToOtherUsers(const QString &folder) {
        const QString path = QDir::toNativeSeparators(QDir(folder).absolutePath());
        wchar_t windows[MAX_PATH] = {};
        GetWindowsDirectoryW(windows, MAX_PATH);
        if (path.size() < 3 || path.at(1) != u':' || path.at(0).toUpper() != QChar(windows[0]).toUpper()) return {};
        auto *name = reinterpret_cast<const wchar_t *>(path.utf16());

        PSECURITY_DESCRIPTOR current = nullptr;
        PSID owner = nullptr;
        if (const DWORD code = GetNamedSecurityInfoW(name, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | OWNER_SECURITY_INFORMATION, &owner,
                                                     nullptr, nullptr, nullptr, &current))
            return lastError(code);
        const std::unique_ptr<void, LocalDeleter> holdCurrent(current);
        SECURITY_DESCRIPTOR_CONTROL control = 0;
        DWORD revision = 0;
        // Closed on an earlier start, or arranged by the user: left alone.
        if (GetSecurityDescriptorControl(current, &control, &revision) && (control & SE_DACL_PROTECTED)) return {};

        const QString user = userSid();
        if (user.isEmpty()) return lastError(GetLastError());
        // A Windows service opens the same folder under its own account and must not lock the person out.
        if (user == QLatin1String("S-1-5-18") || user == QLatin1String("S-1-5-19") || user == QLatin1String("S-1-5-20")) return {};
        QString rules = QStringLiteral("D:P(A;OICI;FA;;;%1)(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)").arg(user);
        // Started with another administrator's password, the folder still belongs to the person who made it.
        if (LPWSTR text = nullptr; owner != nullptr && ConvertSidToStringSidW(owner, &text)) {
            if (const QString sid = QString::fromWCharArray(text); sid != user) rules += QStringLiteral("(A;OICI;FA;;;%1)").arg(sid);
            LocalFree(text);
        }
        PSECURITY_DESCRIPTOR wanted = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(reinterpret_cast<const wchar_t *>(rules.utf16()), SDDL_REVISION_1, &wanted, nullptr))
            return lastError(GetLastError());
        const std::unique_ptr<void, LocalDeleter> holdWanted(wanted);
        BOOL present = FALSE, defaulted = FALSE;
        PACL list = nullptr;
        if (!GetSecurityDescriptorDacl(wanted, &present, &list, &defaulted)) return lastError(GetLastError());
        const DWORD code = SetNamedSecurityInfoW(const_cast<wchar_t *>(name), SE_FILE_OBJECT,
                                                 DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr, list, nullptr);
        return code == ERROR_SUCCESS ? QString() : lastError(code);
    }
}
