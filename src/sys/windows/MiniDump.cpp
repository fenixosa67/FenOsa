// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/windows/MiniDump.h"

#include "include/base/Log.h"
#include "include/sys/windows/CrashDumps.h"
#include "FenOsaVersion.h"

#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <csignal>
#include <cstdlib>
#include <exception>
#include <new>
#include <span>

// Most of this runs in a process that is already broken: no Qt, nothing from the heap, only Windows and memory that was set aside before.

namespace {
#if defined(__aarch64__) || defined(_M_ARM64)
    constexpr char crashArch[] = "arm64";
#elif defined(__x86_64__) || defined(_M_X64)
    constexpr char crashArch[] = "amd64";
#elif defined(__i386__) || defined(_M_IX86)
    constexpr char crashArch[] = "386";
#else
    constexpr char crashArch[] = "unknown";
#endif

    // Ends of the program that Windows does not count as a crash get codes of our own.
    enum OwnCrashCode : DWORD {
        CrashTerminate = 0xE0544501,
        CrashPureCall = 0xE0544502,
        CrashInvalidParameter = 0xE0544503,
        CrashAbort = 0xE0544504,
        CrashNewFailed = 0xE0544505,
    };

    constexpr struct {
        DWORD code;
        const char *name;
    } crashNames[] = {
        {EXCEPTION_ACCESS_VIOLATION, "ACCESS_VIOLATION"},
        {EXCEPTION_IN_PAGE_ERROR, "IN_PAGE_ERROR"},
        {EXCEPTION_STACK_OVERFLOW, "STACK_OVERFLOW"},
        {EXCEPTION_ILLEGAL_INSTRUCTION, "ILLEGAL_INSTRUCTION"},
        {EXCEPTION_PRIV_INSTRUCTION, "PRIV_INSTRUCTION"},
        {EXCEPTION_DATATYPE_MISALIGNMENT, "DATATYPE_MISALIGNMENT"},
        {EXCEPTION_ARRAY_BOUNDS_EXCEEDED, "ARRAY_BOUNDS_EXCEEDED"},
        {EXCEPTION_INT_DIVIDE_BY_ZERO, "INT_DIVIDE_BY_ZERO"},
        {EXCEPTION_FLT_DIVIDE_BY_ZERO, "FLT_DIVIDE_BY_ZERO"},
        {EXCEPTION_INVALID_DISPOSITION, "INVALID_DISPOSITION"},
        {EXCEPTION_NONCONTINUABLE_EXCEPTION, "NONCONTINUABLE_EXCEPTION"},
        {0xE06D7363, "C++ exception (unhandled)"},
        {0xC0000409, "STACK_BUFFER_OVERRUN / __fastfail"},
        {0xC0000374, "HEAP_CORRUPTION"},
        {CrashTerminate, "std::terminate (uncaught C++ exception)"},
        {CrashPureCall, "pure virtual call"},
        {CrashInvalidParameter, "CRT invalid parameter"},
        {CrashAbort, "abort()"},
        {CrashNewFailed, "operator new failed"},
    };

    const char *crashName(DWORD code) {
        for (const auto &known : crashNames) {
            if (known.code == code) return known.name;
        }
        return "unknown";
    }

    wchar_t chosenDumpFolder[MAX_PATH] = L"";
    wchar_t earlyDumpFolder[MAX_PATH] = L""; // %TEMP%, as long as nothing is chosen
    bool crashIsWatched = true;
    LONG crashIsBeingSaved = 0;

    // Text that is cut off instead of growing.
    template <typename Char, int Size>
    class FixedText {
    public:
        template <typename Other>
        FixedText &operator<<(const Other *text) {
            while (*text != 0) put(Char(*text++));
            return *this;
        }
        FixedText &operator<<(const SYSTEMTIME &t) {
            number(t.wYear, 4) << "-";
            number(t.wMonth, 2) << "-";
            number(t.wDay, 2) << " ";
            number(t.wHour, 2) << ":";
            number(t.wMinute, 2) << ":";
            return number(t.wSecond, 2);
        }
        FixedText &number(ULONG64 value, int digits = 1, unsigned base = 10) {
            char reversed[24];
            int have = 0;
            for (; value != 0 || have < digits; value /= base) reversed[have++] = "0123456789ABCDEF"[value % base];
            while (have > 0) put(Char(reversed[--have]));
            return *this;
        }
        FixedText &hex(ULONG64 value, int digits) { return (*this << "0x").number(value, digits, 16); }
        FixedText &hex(const void *address) { return hex(reinterpret_cast<ULONG_PTR>(address), 16); }

        [[nodiscard]] const Char *text() const { return m_text; }
        [[nodiscard]] DWORD size() const { return DWORD(m_size); }

    private:
        void put(Char one) {
            if (m_size < Size - 1) m_text[m_size++] = one;
        }

        Char m_text[Size]{}; // the end stays zero
        int m_size = 0;
    };

    // <folder>\FenOsa_<version>_<arch>_<date>-<time>, without the ending.
    using CrashPath = FixedText<wchar_t, MAX_PATH>;
    CrashPath crashFile(const wchar_t *folder, const SYSTEMTIME &t) {
        CrashPath path;
        path << folder << "\\FenOsa_" << FENOSA_VERSION << "_" << crashArch << "_";
        path.number(t.wYear, 4).number(t.wMonth, 2).number(t.wDay, 2) << "-";
        path.number(t.wHour, 2).number(t.wMinute, 2).number(t.wSecond, 2);
        return path;
    }

    // The log's last lines, as they are in memory. Other threads may still write: ask right before use, never keep the answer.
    std::span<const QByteArray *const> lastLogLines() {
        static const QByteArray *lines[Logging::MAX_RECENT_LINES]; // too much for a stack that has just overflowed
        return {lines, size_t(Logging::RecentLinesRaw(lines, Logging::MAX_RECENT_LINES))};
    }

    class CrashOutput {
    public:
        explicit CrashOutput(HANDLE file) : m_file(file) {}
        void bytes(const char *data, DWORD size) const {
            DWORD written = 0;
            WriteFile(m_file, data, size, &written, nullptr);
        }
        CrashOutput &operator<<(const char *text) {
            bytes(text, DWORD(lstrlenA(text)));
            return *this;
        }
        CrashOutput &operator<<(const wchar_t *text) {
            char utf8[MAX_PATH * 3] = "";
            WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof utf8 - 1, nullptr, nullptr);
            return *this << utf8;
        }
        template <int Size>
        CrashOutput &operator<<(const FixedText<char, Size> &line) {
            bytes(line.text(), line.size());
            return *this;
        }

    private:
        HANDLE m_file;
    };

    // The log goes into the dump as well, as a stream of our own.
    MINIDUMP_USER_STREAM logForDump() {
        static char text[128 * 1024];
        ULONG used = 0;
        for (const auto *line : lastLogLines()) {
            if (line == nullptr) continue;
            const auto size = ULONG(line->size());
            if (used + size + 2 >= sizeof text) break;
            CopyMemory(text + used, line->constData(), size);
            CopyMemory(text + used + size, "\r\n", 2);
            used += size + 2;
        }
        return {0x10000, used, text}; // numbers up to 0xFFFF belong to Microsoft
    }

    bool writeDump(const wchar_t *path, EXCEPTION_POINTERS *crash) {
        const auto library = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (library == nullptr) return false;
        const auto write = reinterpret_cast<decltype(&MiniDumpWriteDump)>(reinterpret_cast<void *>(GetProcAddress(library, "MiniDumpWriteDump")));
        if (write == nullptr) return false;
        const auto file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;

        MINIDUMP_EXCEPTION_INFORMATION where{GetCurrentThreadId(), crash, FALSE}; // FALSE: the pointers are this process's own
        auto log = logForDump();
        const MINIDUMP_USER_STREAM_INFORMATION extra{log.BufferSize > 0 ? 1UL : 0UL, &log};
        const bool written = write(GetCurrentProcess(), GetCurrentProcessId(), file, MINIDUMP_TYPE(Sys::CrashDumps::kContents), &where,
                                   const_cast<MINIDUMP_USER_STREAM_INFORMATION *>(&extra), nullptr) != FALSE;
        CloseHandle(file);
        return written;
    }

    void describeException(CrashOutput &out, const EXCEPTION_RECORD &crash) {
        FixedText<char, 512> text;
        text << "exception : ";
        text.hex(crash.ExceptionCode, 8) << " (" << crashName(crash.ExceptionCode) << ")\r\naddress   : ";
        text.hex(crash.ExceptionAddress) << "\r\nflags     : ";
        text.hex(crash.ExceptionFlags, 8) << "\r\nparams    : ";
        text.number(crash.NumberParameters) << "\r\n";
        if (crash.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && crash.NumberParameters >= 2) {
            const auto how = crash.ExceptionInformation[0];
            text << "av        : " << (how == 0 ? "read" : how == 1 ? "write" : "execute") << " at ";
            text.hex(crash.ExceptionInformation[1], 16) << "\r\n";
        }
        out << text;

        HMODULE module = nullptr;
        wchar_t path[MAX_PATH] = L"";
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               static_cast<LPCWSTR>(crash.ExceptionAddress), &module)
            && module != nullptr && GetModuleFileNameW(module, path, MAX_PATH) > 0) {
            FixedText<char, 64> offset;
            offset << " + ";
            offset.hex(reinterpret_cast<ULONG_PTR>(crash.ExceptionAddress) - reinterpret_cast<ULONG_PTR>(module), 16) << "\r\n";
            out << "module    : " << path << offset;
        }
    }

    void writeReport(const wchar_t *path, const SYSTEMTIME &time, const EXCEPTION_POINTERS *crash, bool hasDump) {
        const auto file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return;
        CrashOutput out(file);

        FixedText<char, 512> head;
        head << "FenOsa crash report\r\n===================\r\ntime      : " << time << "\r\nversion   : " << FENOSA_VERSION
             << "\r\narch      : " << crashArch << "\r\nbuilt     : " << __DATE__ << " " << __TIME__ << "\r\npid/tid   : ";
        head.number(GetCurrentProcessId()) << " / ";
        head.number(GetCurrentThreadId()) << "\r\n";
        out << head;
        if (crash != nullptr && crash->ExceptionRecord != nullptr) describeException(out, *crash->ExceptionRecord);
        out << "minidump  : " << (hasDump ? "written alongside this file" : "FAILED to write") << "\r\n\r\n--- recent log ---\r\n";

        const auto lines = lastLogLines();
        for (const auto *line : lines) {
            if (line == nullptr || line->isEmpty()) continue;
            out.bytes(line->constData(), DWORD(line->size()));
            out << "\r\n";
        }
        if (lines.empty()) out << "(no log lines captured)\r\n";
        FlushFileBuffers(file);
        CloseHandle(file);
    }

    // Not a window of Qt: on any thread but its own that would be the next crash.
    void showCrash(const wchar_t *folder, const EXCEPTION_POINTERS *crash) {
        const auto *record = crash != nullptr ? crash->ExceptionRecord : nullptr;
        FixedText<wchar_t, MAX_PATH + 512> text;
        text << "FenOsa " << FENOSA_VERSION << " (" << crashArch << ") crashed.\n\nException: ";
        text.hex(record != nullptr ? record->ExceptionCode : 0, 8) << "\nAddress: ";
        text.hex(record != nullptr ? record->ExceptionAddress : nullptr) << "\n\nA crash report was saved to:\n" << folder
            << "\n\nPlease attach the .txt file (and the .dmp if you can) to a bug report.";
        MessageBoxW(nullptr, text.text(), L"FenOsa crashed", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
    }

    void saveCrash(EXCEPTION_POINTERS *crash) {
        // A second crash, in here or on another thread, must not start all over.
        if (InterlockedExchange(&crashIsBeingSaved, 1) != 0) return;
        Logging::FlushForCrash();

        const auto *chosen = Sys::CrashDumps::chosenFolder();
        const auto *folder = chosen != nullptr ? chosen : earlyDumpFolder;
        if (*folder == 0 || lstrlenW(folder) > MAX_PATH - 64) return; // no room for the names
        SYSTEMTIME now;
        GetLocalTime(&now);
        auto dump = crashFile(folder, now), report = dump;
        dump << ".dmp";
        report << ".txt";

        writeReport(report.text(), now, crash, writeDump(dump.text(), crash));
        if (crashIsWatched) {
            showCrash(folder, crash);
        } else if (const auto errors = GetStdHandle(STD_ERROR_HANDLE); errors != nullptr && errors != INVALID_HANDLE_VALUE) {
            CrashOutput(errors) << "FenOsa crashed; a crash report was saved to " << folder << "\r\n";
        }
    }

    LONG WINAPI onUnhandledException(EXCEPTION_POINTERS *crash) {
        saveCrash(crash);
        return EXCEPTION_EXECUTE_HANDLER;
    }

    // For the ways in which C++ ends a program without an exception of Windows. The address leads here, the dump's stack to the culprit.
    [[noreturn]] void endAsCrash(OwnCrashCode code) {
        CONTEXT here;
        RtlCaptureContext(&here);
        EXCEPTION_RECORD record{};
        record.ExceptionCode = code;
        record.ExceptionFlags = EXCEPTION_NONCONTINUABLE;
#if defined(__aarch64__) || defined(_M_ARM64)
        record.ExceptionAddress = reinterpret_cast<void *>(here.Pc);
#elif defined(__x86_64__) || defined(_M_X64)
        record.ExceptionAddress = reinterpret_cast<void *>(here.Rip);
#else
        record.ExceptionAddress = reinterpret_cast<void *>(here.Eip);
#endif
        EXCEPTION_POINTERS crash{&record, &here};
        saveCrash(&crash);
        TerminateProcess(GetCurrentProcess(), code);
        std::abort(); // not reached
    }

    void catchEndsOfCpp() {
        std::set_terminate([] { endAsCrash(CrashTerminate); });
        std::set_new_handler([] { endAsCrash(CrashNewFailed); });
        _set_purecall_handler([] { endAsCrash(CrashPureCall); });
        _set_invalid_parameter_handler(
            [](const wchar_t *, const wchar_t *, const wchar_t *, unsigned, uintptr_t) { endAsCrash(CrashInvalidParameter); });
        std::signal(SIGABRT, [](int) { endAsCrash(CrashAbort); });
    }

    // Crashes that skip every handler end up with Windows Error Reporting, and its window would hold a service forever. MinGW does not
    // know the function.
    void silenceWindows() {
        constexpr DWORD noUi = 0x20; // WER_FAULT_REPORTING_NO_UI
        const auto set = GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "WerSetFlags");
        if (set != nullptr) reinterpret_cast<HRESULT(WINAPI *)(DWORD)>(reinterpret_cast<void *>(set))(noUi);
#if defined(_MSC_VER) && defined(_DEBUG)
        for (const int kind : {_CRT_ASSERT, _CRT_ERROR}) {
            _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
            _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
        }
#endif
    }

    void findEarlyFolder() {
        const auto length = GetTempPathW(MAX_PATH, earlyDumpFolder);
        if (length == 0 || length >= MAX_PATH) {
            earlyDumpFolder[0] = 0;
        } else if (earlyDumpFolder[length - 1] == L'\\') {
            earlyDumpFolder[length - 1] = 0;
        }
    }
}

const wchar_t *Sys::CrashDumps::chosenFolder() { return *chosenDumpFolder != 0 ? chosenDumpFolder : nullptr; }

bool Sys::CrashDumps::someoneWatches() { return crashIsWatched; }

void Windows_SetCrashHandler(bool interactive) {
    crashIsWatched = interactive;
    findEarlyFolder();
    SetErrorMode(interactive ? SEM_FAILCRITICALERRORS : SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    if (!interactive) silenceWindows();
    SetUnhandledExceptionFilter(onUnhandledException);
    // What Windows leaves after a stack overflow is not enough to write a dump. Counts for this thread only.
    ULONG spare = 64 * 1024;
    SetThreadStackGuarantee(&spare);
    catchEndsOfCpp();
}

bool Windows_WindowStationVisible() {
    const auto station = GetProcessWindowStation();
    if (station == nullptr) return false;
    USEROBJECTFLAGS about{};
    DWORD needed = 0;
    // No answer: better a box too many than a crash that nobody hears of.
    return !GetUserObjectInformationW(station, UOI_FLAGS, &about, sizeof about, &needed) || (about.dwFlags & WSF_VISIBLE) != 0;
}

void Windows_SetCrashDumpPath() {
    const auto *folder = Logging::CrashDirNative();
    if (folder != nullptr && *folder != 0) lstrcpynW(chosenDumpFolder, folder, MAX_PATH);
}
