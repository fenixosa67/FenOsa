// FenOsa · 2026-12-23 · GPL-3.0
#include "include/startup/LaunchMode.h"

#include <QByteArray>
#include <QtEnvironmentVariables>

#include <algorithm>
#include <cstdio>
#include <string_view>

#ifdef Q_OS_WIN
#include <io.h>
#include <windows.h>
#endif

namespace Fenosa {
    namespace {
        bool wantsHeadless() {
            const auto value = qgetenv("FENOSA_HEADLESS").trimmed().toLower();
            constexpr std::string_view no[]{"", "0", "false", "no", "off"};
            return std::ranges::find(no, std::string_view(value.constData(), size_t(value.size()))) == std::end(no);
        }

#ifdef Q_OS_WIN
        bool leadsSomewhere(FILE *stream, DWORD which) {
            const auto handle = GetStdHandle(which);
            return _fileno(stream) >= 0 && handle != nullptr && handle != INVALID_HANDLE_VALUE && GetFileType(handle) != FILE_TYPE_UNKNOWN;
        }
#endif
    } // namespace

    Launch launchMode(int argc, const char *const *argv) {
        bool dump = false, client = false, headless = wantsHeadless();
        Launch launch;
        for (int i = 1; i < argc && argv[i] != nullptr; i++) {
            std::string_view option = argv[i];
            dump = dump || option == "-dump-configs";
            if (!option.starts_with('-')) continue;
            option.remove_prefix(option.starts_with("--") ? 2 : 1);
            headless = headless || option == "headless";
            client = client || option == "health" || option == "print-connection" || option == "check";
            launch.service = launch.service || option == "service";
        }
        if (dump) launch.mode = LaunchMode::DumpConfigs;
        else if (client) launch.mode = LaunchMode::Client;
        else if (headless) launch.mode = LaunchMode::Headless;
        return launch;
    }

    void useParentConsole() {
#ifdef Q_OS_WIN
        const bool out = leadsSomewhere(stdout, STD_OUTPUT_HANDLE), err = leadsSomewhere(stderr, STD_ERROR_HANDLE);
        if ((out && err) || !AttachConsole(ATTACH_PARENT_PROCESS)) return;
        FILE *stream = nullptr;
        if (!out) freopen_s(&stream, "CONOUT$", "w", stdout);
        if (!err) freopen_s(&stream, "CONOUT$", "w", stderr);
#endif
    }
} // namespace Fenosa
