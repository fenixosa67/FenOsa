// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <windows.h>
#include <dbghelp.h>

// Shared by the crash handler and the request to Windows. Only for .cpp files.
namespace Sys::CrashDumps {
    // IndirectlyReferencedMemory lets a debugger show the objects that the stacks point to.
    inline constexpr DWORD kContents = MiniDumpWithDataSegs | MiniDumpWithHandleData | MiniDumpWithUnloadedModules
        | MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithProcessThreadData | MiniDumpWithThreadInfo;

    // nullptr until Windows_SetCrashDumpPath().
    const wchar_t *chosenFolder();
    bool someoneWatches();
}
