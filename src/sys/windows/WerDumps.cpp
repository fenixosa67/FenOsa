// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/windows/MiniDump.h"

#include "include/base/Log.h"
#include "include/sys/windows/CrashDumps.h"

#include <QCoreApplication>
#include <QFileInfo>

// "LocalDumps" of Windows Error Reporting. Windows reads it from the part of the registry that belongs to the whole computer and nowhere
// else, hence the administrator rights.

namespace {
    enum class DumpRequest { Written, Kept, Failed };

    const QString coreProgram = QStringLiteral("FenOsaCore.exe");

    void setDword(HKEY key, const wchar_t *name, DWORD value) {
        RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE *>(&value), sizeof value);
    }

    DumpRequest requestDumps(const QString &program, const QString &folder, bool keepExisting) {
        const QString path = QStringLiteral("SOFTWARE\\Microsoft\\Windows\\Windows Error Reporting\\LocalDumps\\") + program;
        const auto *name = qUtf16Printable(path);
        HKEY key = nullptr;
        // Looking needs no rights, so a request that is there is not mistaken for a failure.
        if (keepExisting && RegOpenKeyExW(HKEY_LOCAL_MACHINE, name, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
            RegCloseKey(key);
            return DumpRequest::Kept;
        }
        DWORD found = 0;
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, name, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &key, &found) != ERROR_SUCCESS) {
            return DumpRequest::Failed;
        }
        const bool keep = keepExisting && found == REG_OPENED_EXISTING_KEY; // somebody was faster
        if (!keep) {
            RegSetValueExW(key, L"DumpFolder", 0, REG_EXPAND_SZ, reinterpret_cast<const BYTE *>(folder.utf16()),
                           DWORD((folder.size() + 1) * qsizetype(sizeof(wchar_t))));
            setDword(key, L"DumpCount", 5);
            setDword(key, L"DumpType", 0); // 0: CustomDumpFlags decides
            setDword(key, L"CustomDumpFlags", Sys::CrashDumps::kContents);
        }
        RegCloseKey(key);
        return keep ? DumpRequest::Kept : DumpRequest::Written;
    }
}

void Windows_ConfigureWER() {
    if (Sys::CrashDumps::chosenFolder() == nullptr) return;
    const auto folder = QString::fromWCharArray(Sys::CrashDumps::chosenFolder());
    const auto program = QFileInfo(QCoreApplication::applicationFilePath()).fileName();
    const bool keepExisting = !Sys::CrashDumps::someoneWatches();
    // The core is a process of its own; when Go gives up there, nothing in this one notices.
    const auto app = requestDumps(program, folder, keepExisting);
    const auto core = requestDumps(coreProgram, folder, keepExisting);

    if (app == DumpRequest::Failed || core == DumpRequest::Failed) {
        LOG_INFO("WER LocalDumps not registered (needs admin); crashes that bypass the exception filter will go to %LOCALAPPDATA%\\CrashDumps if "
                 "LocalDumps is enabled machine-wide");
    } else if (app != core) {
        const bool wroteApp = app == DumpRequest::Written;
        LOG_INFO(QStringLiteral("WER LocalDumps registered for %1; the existing key for %2 was left as is")
                     .arg(wroteApp ? program : coreProgram, wroteApp ? coreProgram : program));
    } else if (app == DumpRequest::Kept) {
        LOG_INFO(QStringLiteral("WER LocalDumps already registered for %1 and FenOsaCore.exe; left as is").arg(program));
    } else {
        LOG_INFO(QStringLiteral("WER LocalDumps registered for %1 and FenOsaCore.exe").arg(program));
    }
}

bool Windows_RegisterWerDumps(const wchar_t *guiExeName, const wchar_t *folder) {
    const auto program = QString::fromWCharArray(guiExeName), place = QString::fromWCharArray(folder);
    if (program.isEmpty() || place.isEmpty()) return false;
    const auto app = requestDumps(program, place, false);
    const auto core = requestDumps(coreProgram, place, false);
    return app == DumpRequest::Written && core == DumpRequest::Written;
}
