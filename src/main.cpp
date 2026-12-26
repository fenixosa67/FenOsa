// FenOsa · 2026-12-22 · GPL-3.0
// From the command line to the main window. The order matters: each step uses what the steps above it have prepared.
#include <QApplication>
#include <QDir>
#include <QMessageBox>

#include <cstdio>
#include <cstdlib>
#include <optional>

#include "include/api/RPC.h"
#include "include/engine/EngineHost.h"
#include "include/engine/app/ConfigDump.h"
#include "include/engine/app/ExitCodes.h"
#include "include/engine/headless/Run.h"
#include "include/database/DatabaseManager.h"
#include "include/base/Base.h"
#include "include/base/Log.h"
#include "include/base/Notice.h"
#include "include/startup/CommandLine.h"
#include "include/startup/DataFolder.h"
#include "include/startup/Desktop.h"
#include "include/startup/FolderClaim.h"
#include "include/startup/FolderLock.h"
#include "include/startup/InstanceChannel.h"
#include "include/startup/Languages.h"
#include "include/startup/LaunchMode.h"
#include "include/startup/OpenFolder.h"
#include "include/startup/PreviousCopy.h"
#include "include/startup/Removal.h"
#include "include/startup/StopSignals.h"
#include "include/sys/ChildGroup.h"
#include "include/sys/ServiceManager.hpp"
#include "include/ui/fenosa/Window.h"

#ifdef Q_OS_WIN
#include "include/sys/CoreElevation.hpp"
#include "include/sys/windows/Hardening.h"
#include "include/sys/windows/MiniDump.h"
#endif
#ifdef Q_OS_LINUX
#include "include/sys/linux/coreDump.h"
#endif

namespace {
    // A signal, or the end of the session: nobody is there to answer a question, so no window is asked.
    void stopNow(int = 0) {
        // The teardown leaves by itself. Entering it again from one of its own event loops would wait for ever.
        if (Fenosa::leaving()) return;
        if (auto *host = Engine::host()) host->shutdown();
        QCoreApplication::exit(0);
    }

    // The ways to run that have no window. Nothing: this is an ordinary start.
    std::optional<int> runWithoutWindow(int argc, char *argv[]) {
        auto launch = Fenosa::launchMode(argc, argv);
#ifdef Q_OS_WIN
        if (launch.service) {
            if (!Sys::ServiceManager::StartServiceDispatcher()) {
                Fenosa::useParentConsole();
                if (_fileno(stderr) >= 0) {
                    std::fputs("--service is for the Windows Service Control Manager. Install the service with install-service.bat, "
                               "or start Feno without --service.\n", stderr);
                    std::fflush(stderr);
                }
                return Engine::ExitCode::Usage;
            }
            // A service has no desktop to show a window on.
            if (launch.mode == Fenosa::LaunchMode::Window) launch.mode = Fenosa::LaunchMode::Headless;
        }
#endif
        switch (launch.mode) {
            case Fenosa::LaunchMode::Window:
                return std::nullopt;
            case Fenosa::LaunchMode::DumpConfigs:
                return Engine::RunConfigDump(argc, argv);
            case Fenosa::LaunchMode::Headless:
            case Fenosa::LaunchMode::Client:
                break;
        }
        const int code = Headless::run(argc, argv, launch);
        // The very last thing: Windows may end the process, or start the next one, as soon as the service reports its stop.
        Sys::ServiceManager::NotifyStopped(code);
        return code;
    }

    void explainOwner(const Fenosa::Claim &claim, const QDir &folder, bool quiet) {
        Fenosa::useLanguage(Fenosa::Language::Russian);
        const auto path = QDir::toNativeSeparators(folder.absolutePath());
        const auto pid = claim.pid;
        const bool headless = claim.outcome == Fenosa::Claim::Outcome::TakenByHeadless;
        QString text;
        if (headless) {
            text = pid > 0 ? QObject::tr("Feno is running in the background (PID %1). Stop the service or use fenosactl.").arg(pid)
                           : QObject::tr("Feno is running in the background. Stop the service or use fenosactl.");
        } else {
            const auto owner = pid > 0 ? QObject::tr("Another Feno instance (PID %1)").arg(pid) : QObject::tr("Another Feno instance");
            text = QObject::tr("%1 is using this data directory:\n%2").arg(owner, path);
        }
        std::fputs(qPrintable(QStringLiteral("%1 [%2]\n").arg(text, path)), stderr);
        // Started with the system, the program must not greet the user with a message.
        if (quiet) return;
        if (headless) QMessageBox::information(nullptr, QStringLiteral("Feno"), text);
        else QMessageBox::warning(nullptr, QStringLiteral("Feno"), text);
    }

    int runWindow(QApplication &app) {
        SetNoticeSink([](const Notice &notice) { ShowPassiveWarning(notice.title, notice.text); });
        Fenosa::LaunchInbox inbox;
        Fenosa::collectOpenEvents(app, inbox);
        Fenosa::useBundledEmoji();

        // Takes the option of a restart out of the arguments, and on Windows waits for the previous copy to end.
        auto arguments = QCoreApplication::arguments();
        const Fenosa::PreviousCopy previousCopy(arguments);
        // Before the working folder changes: files are named relative to it.
        const auto commandLine = Fenosa::CommandLine::parse(arguments);
        const bool intoTray = commandLine.options.contains(QStringLiteral("-tray"));

        const QDir programFolder(QCoreApplication::applicationDirPath());
        QDir::setCurrent(programFolder.path());
        const auto folder = Fenosa::DataFolder::choose(arguments, programFolder);
        dataFolder = folder.root.absolutePath();

        // One copy of the program per data folder. Until the folder is ours, nothing in it may be touched.
        const auto request = commandLine.request.toLines();
        Fenosa::FolderLock lock;
        const auto claim = Fenosa::claimFolder(lock, folder.config, request, previousCopy, Fenosa::Neighbours::of(folder));
        if (claim.outcome == Fenosa::Claim::Outcome::HandedOver) return 0;
        if (claim.outcome != Fenosa::Claim::Outcome::Ours) {
            explainOwner(claim, folder.root, intoTray);
            return 0;
        }

        // Open before the database: its migration may take a while, and a copy started meanwhile should not wait for it.
        // For this user only, because a line may hold the link of a subscription.
        const auto channelName = folder.channelName();
        Fenosa::InstanceChannel channel(channelName, QLocalServer::UserAccessOption);
        if (!channel.open()) {
            const auto text = QStringLiteral("Failed to start the instance server %1: %2").arg(channelName, channel.error());
            std::fputs(qPrintable(text + u'\n'), stderr);
            Fenosa::warnLostRequest(request);
            QMessageBox::critical(nullptr, QStringLiteral("Feno"), text);
            return 1;
        }
#ifdef Q_OS_UNIX
        // Not earlier: without a data folder there is nothing to put in order, and a signal may simply end the program.
        Fenosa::StopSignals::collect({}, stopNow);
#endif
        inbox.put(commandLine.request);
        QObject::connect(&channel, &Fenosa::InstanceChannel::visited, [] { AskWindow(WindowRequest::Raise, {}); });
        QObject::connect(&channel, &Fenosa::InstanceChannel::lineReceived, [&inbox](QLocalSocket *, const QString &line) {
            inbox.put(Fenosa::LaunchRequest::fromLine(line));
        });
        // Connected before anyone else's: the log must close whatever happens in their handlers, or the next start reports a crash.
        QObject::connect(&app, &QCoreApplication::aboutToQuit, &channel, [&channel] {
            channel.close();
            Logging::Shutdown();
        });

        Fenosa::openFolder(folder, arguments);
        const auto &settings = Configs::dataManager->settingsRepo;
        Fenosa::useBundledPlugins();
        Fenosa::startCoreThread();

#ifdef Q_OS_WIN
        if (Fenosa::continueAsAdministrator(channel, inbox, commandLine)) return 0;
#endif
        if (settings->start_minimal) settings->flag_tray = true;
        // The language of the window. The stored choice is for the headless mode.
        Fenosa::useLanguage(Fenosa::Language::Russian);
        // Not before the folder is ours: opening the log empties the one of the running copy.
        Fenosa::startLog(folder);
        Fenosa::onSessionEnd(app, [] { stopNow(); });

        API::defaultClient = new API::Client();
        Sys::ChildGroup::Use();
        Engine::EngineHost::create();
        auto *window = new Fenosa::Window;
        window->start();
        Fenosa::tellAboutHeadlessCopy();
        Configs::dataManager->RunDeferredMaintenance();
        if (Logging::PreviousSessionCrashed()) {
            LogForUser(QObject::tr("[Warn] Feno did not shut down cleanly last time. "
                                    "Diagnostics were saved to: %1").arg(Logging::LogDir()));
        }
        inbox.deliverTo([window](const Fenosa::LaunchRequest &opened) { window->open(opened); });

#ifdef Q_OS_UNIX
        // Not earlier: a dialog above has an event loop of its own, and leaving the program from there does nothing.
        Fenosa::StopSignals::onFirst([] { stopNow(); });
#endif
        return QApplication::exec();
    }

    // Everything is saved and closed by now, but work on threads of its own may still go on: the list of the installed programs,
    // a request. The ordinary way out of main() destroys what such a thread uses, the tables of Qt itself among it, and it crashes.
    [[noreturn]] void leaveAtOnce(int code) {
        std::fflush(nullptr);
        std::_Exit(code);
    }
} // namespace

int main(int argc, char *argv[]) {
#ifdef Q_OS_WIN
    Sys::Hardening::restrictDllSearch();
    // The small helper that Windows starts with administrator rights: no log, no settings, no window.
    if (Sys::CoreElevation::IsHelperInvocation(argc, argv)) {
        Fenosa::takeBackBeforeRemoval(argc, argv);
        return Sys::CoreElevation::RunHelper(argc, argv);
    }
#endif
    Logging::InstallQtMessageHandler();
    // Before the crash handler, whose message would wait for a click that never comes.
    if (const auto code = runWithoutWindow(argc, argv)) leaveAtOnce(*code);
#ifdef Q_OS_WIN
    Windows_SetCrashHandler(Windows_WindowStationVisible());
#endif
#ifdef Q_OS_LINUX
    enable_core_dumps();
#endif
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    int code;
    {
        QApplication app(argc, argv);
        // Closing the window leaves the program in the tray.
        QApplication::setQuitOnLastWindowClosed(false);
        code = runWindow(app);
    }
    leaveAtOnce(code);
}
