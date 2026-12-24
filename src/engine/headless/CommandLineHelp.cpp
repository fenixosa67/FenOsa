// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/CommandLine.h"

#include <QCommandLineOption>

namespace Headless {
    namespace {
        struct DeclaredOption {
            const char *name;
            const char *value; // what the value is called; nullptr: the option has none
            const char *help;  // nullptr: not in the help
        };

#ifdef Q_OS_WIN
        constexpr bool serviceIsKnown = true;
        constexpr char dataFolderHelp[] =
            "Data directory (FENOSA_DATA_DIR). Default: %ProgramData%\\FenOsa with --service or as LocalSystem, "
            "else the per-user configuration directory (%LOCALAPPDATA%\\FenOsa). A portable desktop install keeps "
            "its data next to the program: pass --data-dir <program directory> to share it.";
#else
        constexpr bool serviceIsKnown = false;
        constexpr char dataFolderHelp[] =
            "Data directory (FENOSA_DATA_DIR). Default: $STATE_DIRECTORY, then /var/lib/fenosa as root on Linux "
            "(/Library/Application Support/FenOsa on macOS), else the per-user configuration directory (such as "
            "~/.config/FenOsa). A portable desktop install keeps its data next to the program: pass --data-dir "
            "<program directory> to share it.";
#endif

        constexpr char serviceHelp[] =
            "Run as a Windows service, started by the Service Control Manager (install-service.bat); started "
            "any other way it exits 64. The data directory defaults to %ProgramData%\\FenOsa, and a restart "
            "request exits 75 for the service's recovery actions.";

        // In the order of the help. --service is declared everywhere, because only then can its misuse be explained.
        constexpr DeclaredOption declaredOptions[] = {
            {Option::kHeadless, nullptr, nullptr},
            {Option::kDataFolder, "DIR", dataFolderHelp},
            {Option::kRestartMode, "MODE",
             "What a restart request (exit code 75) does: exit leaves it to the service manager, exec re-runs FenOsa "
             "in place (on Windows: starts a new FenOsa process), auto picks exit under systemd, launchd, a container "
             "init or as a Windows service and exec otherwise (FENOSA_RESTART_MODE). Default: auto."},
            {Option::kNoResume, nullptr, "Do not reconnect the last profile at start (FENOSA_RESUME=0)."},
            {Option::kNoKillSwitch, nullptr,
             "Keep the kill switch off for this run even when the settings turn it on; profiles stay refused "
             "until kill_switch is turned off (FENOSA_KILL_SWITCH=0)."},
            {Option::kLogFormat, "FORMAT",
             "Log format on stderr: auto, journal (systemd priority prefixes) or plain (FENOSA_LOG_FORMAT). "
             "Default: auto."},
            {Option::kApiListen, "LISTEN",
             "FenOsa API listener: PORT, IPv4:PORT, [IPv6]:PORT, *:PORT, or off (FENOSA_API_LISTEN). Default: "
             "127.0.0.1:19095, unless the settings enable the API."},
            {Option::kApiKeyFile, "FILE",
             "FenOsa API key file; it must exist (create it with: fenosactl keygen -o FILE) "
             "(FENOSA_API_KEY_FILE). Default: <data dir>/config/api.key, created on the first start."},
            {Option::kApiAdminLan, nullptr,
             "Accept management requests from the local network, not only from this device "
             "(FENOSA_API_ADMIN_LAN=1)."},
            {Option::kApiAllow, "LIST",
             "Addresses or subnets allowed to use a non-local API listener, separated by commas or spaces "
             "(FENOSA_API_ALLOW). An empty value, or one with only separators, exits 64; leave FENOSA_API_ALLOW "
             "unset to allow every address."},
            {Option::kHealth, nullptr,
             "Ask the running instance for its health and print one JSON line; exit 0 healthy, 1 not healthy "
             "or starting, 2 no answer."},
            {Option::kPrintConnection, nullptr,
             "Print \"export THRONE_ADDR=...\" and \"export THRONE_KEY_FILE=...\" lines for fenosactl: "
             "eval \"$(FenOsa --print-connection)\"."},
            {Option::kCheck, nullptr,
             "Check whether this host can run FenOsa headless (data dir, TLS, core, Tun, kill switch, ports) "
             "and print one line per item."},
            {Option::kService, nullptr, serviceIsKnown ? serviceHelp : nullptr},
            {Option::kDebug, nullptr, "Debug logging."},
        };

        QCommandLineOption toQt(const DeclaredOption &declared) {
            QStringList names{QLatin1String(declared.name)};
            if (declared.name == Option::kDataFolder) names << QLatin1String(Option::kDataFolderOfWindow);
            QCommandLineOption option(names, QString::fromUtf8(declared.help), QString::fromLatin1(declared.value));
            if (declared.help == nullptr) option.setFlags(QCommandLineOption::HiddenFromHelp);
            return option;
        }

        constexpr char helpAfterOptions[] =
            "\n"
            "Environment:\n"
            "  FENOSA_HEADLESS=1   run headless without --headless\n"
            "  Every option above names its variable; a flag wins over its variable.\n"
            "\n"
            "Exit codes:\n"
            "  0   stopped (SIGTERM, SIGINT, Ctrl+C, a service stop, fenosactl shutdown); --health: healthy; --check:\n"
            "      nothing failed\n"
            "  1   start failed (data dir lock, instance socket, database (transient), core IPC listener, API address\n"
            "      never appeared); --health: not healthy or still starting; --check: an item failed\n"
            "  2   --health: no instance answered; --print-connection: the API is off or not listening, or its key is not\n"
            "      in a file\n"
            "  3   the data directory is in use by another FenOsa\n"
            "  64  bad option, option value or environment value; --service not started by the Windows service manager\n"
            "  70  the core kept failing and FenOsa gave up, or it was not usable for 60 s (see Recovery)\n"
            "  71  the progress watchdog found the engine stuck (a profile connecting for 180 s or stopping for 90 s)\n"
            "  75  restart requested (fenosactl restart, SIGHUP, backup restore) with --restart-mode exit, or as a\n"
            "      Windows service\n"
            "  78  configuration error (data directory, API key file, API listener, unusable database file)\n"
            "\n"
            "Recovery:\n"
            "  If saved settings keep FenOsa unreachable (kill switch, Tun), start it once with --no-resume\n"
            "  --no-kill-switch: no profile starts and the kill switch stays off for that run, so fenosactl on this host\n"
            "  can change the settings. After three boots in a row without a working core, FenOsa stays up (degraded\n"
            "  core_gave_up) instead of exiting 70 or 71, so the API stays reachable.\n"
#ifdef Q_OS_WIN
            "\n"
            "Windows:\n"
            "  FenOsa.exe returns to the prompt at once. For the exit code run it with start \"\" /wait FenOsa.exe ... in\n"
            "  cmd, or with Start-Process -Wait -PassThru in PowerShell.\n"
#endif
            ;
    } // namespace

    void CommandLine::declare() {
        // First of all: otherwise -appdata would be read as seven options of one letter.
        m_parser.setSingleDashWordOptionMode(QCommandLineParser::ParseAsLongOptions);
        m_parser.setApplicationDescription(QStringLiteral(
            "FenOsa without a window, driven through the FenOsa API (fenosactl). One or two dashes both work for every option."));
        m_parser.addHelpOption();
        m_parser.addVersionOption();
        for (const auto &declared : declaredOptions) m_parser.addOption(toQt(declared));
    }

    QString CommandLine::help() const {
        return m_parser.helpText() + QLatin1String(helpAfterOptions);
    }
} // namespace Headless
