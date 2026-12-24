// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/base/Log.h"
#include "include/engine/headless/RestartMode.h"
#include "include/engine/headless/Words.h"
#include "include/startup/LaunchMode.h"

#include <QCommandLineParser>
#include <QDir>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <optional>

namespace Headless {
    // The names of the options; one or two dashes both work.
    namespace Option {
        inline constexpr char kDataFolder[] = "data-dir";
        inline constexpr char kDataFolderOfWindow[] = "appdata"; // the name that the version with a window knows
        inline constexpr char kRestartMode[] = "restart-mode";
        inline constexpr char kNoResume[] = "no-resume";
        inline constexpr char kNoKillSwitch[] = "no-kill-switch";
        inline constexpr char kLogFormat[] = "log-format";
        inline constexpr char kApiListen[] = "api-listen";
        inline constexpr char kApiKeyFile[] = "api-key-file";
        inline constexpr char kApiAdminLan[] = "api-admin-lan";
        inline constexpr char kApiAllow[] = "api-allow";
        inline constexpr char kHealth[] = "health";
        inline constexpr char kPrintConnection[] = "print-connection";
        inline constexpr char kCheck[] = "check";
        inline constexpr char kService[] = "service";
        inline constexpr char kHeadless[] = "headless";
        inline constexpr char kDebug[] = "debug";
    } // namespace Option

    // Questions about a data folder. The program answers and ends.
    enum class Question { None, Health, Connection, Check };

    struct Options {
        QString dataFolder;  // absolute; empty: see DataPlace
        RestartMode restart = RestartMode::Auto;
        bool resume = true;
        bool killSwitchOff = false; // for this run, whatever the settings say
        bool service = false;       // started by Windows as a service
        Logging::StdFormat logFormat = Logging::StdFormat::Auto;
        Question question = Question::None;
        bool debug = false;
        QString startedBy; // what made this a run without a window, for the log
    };

    // The command line and the environment variables that stand in for it. An option counts more than its variable.
    class CommandLine {
    public:
        enum class Verdict { Run, Help, Version, Mistake };

        // Relative paths start at startFolder.
        CommandLine(const QProcessEnvironment &env, const QDir &startFolder);

        // launch: what the program has taken itself for before it could read the options properly.
        Verdict read(const QStringList &arguments, const Fenosa::Launch &launch);
        [[nodiscard]] const Options &options() const { return m_options; }
        [[nodiscard]] const QString &mistake() const { return m_mistake; }
        [[nodiscard]] QString help() const;

        // ---- For ApiOptions ----

        struct Given {
            QString text;
            QString name; // "--api-listen" or "FENOSA_API_LISTEN"
            bool onCommandLine = false;
        };
        // An empty variable is as good as none, unless emptyCounts.
        [[nodiscard]] std::optional<Given> given(const char *option, const char *variable, bool emptyCounts = false) const;
        [[nodiscard]] bool has(const char *option) const { return m_parser.isSet(QLatin1String(option)); }
        [[nodiscard]] QString variable(const char *name) const { return m_env.value(QLatin1String(name)); }
        [[nodiscard]] QString absolute(const QString &path) const { return QDir::cleanPath(m_startFolder.absoluteFilePath(path)); }

    private:
        void declare(); // CommandLineHelp.cpp

        bool takeQuestion(bool expected);
        bool takeService(bool startedAsService);
        void takeStarter();
        bool takeDataFolder();
        bool takeSwitch(const char *name, bool meaning, bool &target);
        template <typename Meaning, size_t N>
        bool takeWord(const std::optional<Given> &value, const Word<Meaning> (&words)[N], Meaning &target);
        bool wrong(const QString &mistake);

        QCommandLineParser m_parser;
        QProcessEnvironment m_env;
        QDir m_startFolder;
        Options m_options;
        QString m_mistake;
    };
} // namespace Headless
