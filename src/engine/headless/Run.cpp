// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/Run.h"

#include "FenOsaVersion.h"
#include "include/base/App.h"
#include "include/base/Log.h"
#include "include/engine/app/ExitCodes.h"
#include "include/engine/headless/ApiOptions.h"
#include "include/engine/headless/ClientCommands.h"
#include "include/engine/headless/CommandLine.h"
#include "include/engine/headless/Console.h"
#include "include/engine/headless/DataPlace.h"
#include "include/engine/headless/Predecessor.h"
#include "include/engine/headless/ServerRun.h"
#include "include/engine/headless/StartAgain.h"
#include "include/engine/headless/preflight/Preflight.h"
#include "include/startup/FolderLock.h"

#include <QCoreApplication>

#include <optional>
#include <utility>

#ifdef Q_OS_WIN
#include "include/sys/windows/MiniDump.h"
#endif
#ifdef Q_OS_UNIX
#include <signal.h>
#endif

namespace Headless {
    namespace {
        void prepareProcess(const Fenosa::Launch &launch) {
#ifdef Q_OS_WIN
            Windows_SetCrashHandler(false);
            // A service has no console that it could use.
            if (!launch.service) Fenosa::useParentConsole();
#else
            Q_UNUSED(launch)
            // When the reader of our log ends, only the writing may fail.
            ::signal(SIGPIPE, SIG_IGN);
#endif
        }

        int refuse(const QString &why, int exitCode) {
            printNote(why);
            return exitCode;
        }

        // The command line alone may be the end of it: a mistake, or a question about the program itself.
        std::optional<int> readOptions(CommandLine &line, const Fenosa::Launch &launch) {
            switch (line.read(QCoreApplication::arguments(), launch)) {
                case CommandLine::Verdict::Help:
                    printLine(line.help().trimmed());
                    return Engine::ExitCode::Ok;
                case CommandLine::Verdict::Version:
                    printLine(QStringLiteral("FenOsa " FENOSA_VERSION));
                    return Engine::ExitCode::Ok;
                case CommandLine::Verdict::Mistake:
                    return refuse(line.mistake() + QStringLiteral("\nThe options: FenOsa --headless --help"), Engine::ExitCode::Usage);
                case CommandLine::Verdict::Run:
                    break;
            }
            return std::nullopt;
        }

        int refuseFolder(Question question, const QString &problem) {
            if (question != Question::Check) return refuse(problem, Engine::ExitCode::Config);
            // For --check it is a result like any other.
            printLine(QStringLiteral("[FAIL] data dir: ") + problem);
            return Engine::ExitCode::Fatal;
        }

        int answer(Question question, const Preflight::Subject &subject) {
            const auto &root = subject.folder.root;
            if (question == Question::Health) return printHealth(root);
            if (question == Question::Connection) return printConnection(root, subject.api);
            return Preflight::run(subject);
        }
    } // namespace

    int run(int argc, char **argv, const Fenosa::Launch &launch) {
        const qint64 bootMs = MonotonicMs();
        Invocation invocation(argc, argv);
        prepareProcess(launch);
        // A script reads the answer from stdout. In stderr it should find nothing but trouble.
        const bool asks = launch.mode == Fenosa::LaunchMode::Client;
        Logging::EnableStdSink(asks ? Logging::Level::Warn : Logging::Level::Info);

        // The first of all, so that the data folder stays ours until everything else is gone.
        Fenosa::FolderLock lock;
        QCoreApplication app(argc, argv);
        QCoreApplication::setApplicationName(QStringLiteral("FenOsa"));
        QCoreApplication::setApplicationVersion(QStringLiteral(FENOSA_VERSION));
        invocation.program = QCoreApplication::applicationFilePath();

        qputenv("QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES", "1");
        const auto env = QProcessEnvironment::systemEnvironment();
        Predecessor predecessor(env);

        CommandLine line(env, invocation.folder);
        if (const auto done = readOptions(line, launch)) return *done;
        const auto &options = line.options();
        Logging::SetStdFormat(options.logFormat);
        if (options.debug) Logging::EnableStdSink(Logging::Level::Debug);

        RemoteApi::Overlay api;
        if (const auto mistake = readApiOptions(line, api); !mistake.isEmpty()) return refuse(mistake, Engine::ExitCode::Usage);

        DataPlace place(options.dataFolder, options.service, env);
        if (!place.find() || !(asks ? place.inspect() : place.prepare())) return refuseFolder(options.question, place.problem());
        const auto folder = place.folder();
        dataFolder = folder.root.absolutePath();
        if (options.question != Question::None) return answer(options.question, {options, api, folder, place.source(), env});

        if (const auto problem = readNamedKey(api); !problem.isEmpty()) return refuse(problem, Engine::ExitCode::Config);
        const auto restart = chooseRestart(options.restart, env, invocation.parentPid);
        return ServerRun({options, api, folder, place.source(), restart, bootMs}, std::move(invocation), predecessor, lock).run();
    }
} // namespace Headless
