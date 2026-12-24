// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/ServerRun.h"

#include "FenOsaVersion.h"
#include "include/api/RPC.h"
#include "include/base/Log.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/EngineHost.h"
#include "include/engine/RuntimeOptions.h"
#include "include/engine/app/ExitCodes.h"
#include "include/engine/headless/ApiOptions.h"
#include "include/engine/headless/Console.h"
#include "include/engine/headless/InstanceServer.h"
#include "include/engine/headless/OpenFailure.h"
#include "include/engine/headless/Predecessor.h"
#include "include/engine/headless/Runtime.h"
#include "include/engine/headless/ServiceLink.h"
#include "include/engine/headless/Status.h"
#include "include/engine/supervisor/CoreSupervisor.h"
#include "include/startup/FolderClaim.h"
#include "include/startup/FolderLock.h"
#include "include/startup/InstanceChannel.h"
#include "include/startup/OpenFolder.h"
#include "include/startup/PreviousCopy.h"
#include "include/sys/ChildGroup.h"
#include "include/sys/HostPresence.hpp"
#include "include/sys/KillSwitch.hpp"
#include "include/sys/ServiceManager.hpp"

#include <QCoreApplication>
#include <QStringList>

#include <chrono>
#include <exception>
#include <utility>

namespace Headless {
    namespace {
        namespace ExitCode = Engine::ExitCode;
        namespace Service = Sys::ServiceManager;

        // An old database may have to be converted first, and that must not run into the time limit for the start.
        constexpr std::chrono::microseconds timeToOpen = std::chrono::seconds(120);

        QString nativePath(const Fenosa::DataFolder &folder) {
            return QDir::toNativeSeparators(folder.root.absolutePath());
        }

        // For the log: which of the three has the say about the API.
        QString describeApi(const RemoteApi::Overlay &api) {
            const auto source = api.listenSource == RemoteApi::ConfigSource::Flags ? QStringLiteral("flags") : QStringLiteral("environment");
            if (isSwitchedOff(api)) return QStringLiteral("API off (%1)").arg(source);
            if (api.port) return QStringLiteral("API listener from the ") + source;
            return QStringLiteral("API from the settings, else 127.0.0.1:19095");
        }

#ifdef Q_OS_WIN
        // Windows may end the process as soon as this returns, so everything has to happen in here.
        void onSessionEnd() {
            const bool leavesAlready = Fenosa::leaving();
            // Also makes a stop of a restart: nothing may start again now.
            if (auto *runtime = Runtime::current()) runtime->exits().leaveAtOnce(QStringLiteral("the Windows session is ending"));
            if (auto *engine = Engine::host()) engine->shutdown(false);
            Logging::Shutdown();
            // A shutdown that was running before ends the main loop by itself.
            if (!leavesAlready) QCoreApplication::exit(ExitCode::Ok);
        }
#endif
    } // namespace

    ServerRun::ServerRun(Plan plan, Invocation invocation, Predecessor &predecessor, Fenosa::FolderLock &lock)
        : m_plan(std::move(plan)), m_invocation(std::move(invocation)), m_predecessor(predecessor), m_lock(lock) {}

    ServerRun::~ServerRun() {
        if (m_started || !m_channel) return;
        // Without the main loop nobody hears aboutToQuit(). The core would go on without us, the socket would stay, and the next
        // start would take the open log for a crash.
        if (m_engine != nullptr) m_engine->shutdown(false);
        m_channel->close();
        Logging::Shutdown();
    }

    int ServerRun::run() {
        if (!claimFolder() || !openChannel() || !catchStops()) return m_exitCode;
        beginLog();
        if (!openFolder()) return m_exitCode;
        prepareEngine();
        if (!startListener() || !startEngine()) return m_exitCode;
        enterLoop();
        return leaveLoop(QCoreApplication::exec());
    }

    bool ServerRun::refuse(const QString &why, int exitCode) {
        printNote(why);
        m_exitCode = exitCode;
        return false;
    }

    bool ServerRun::giveUp(const QString &why, int exitCode) {
        LOG_ERROR(QStringLiteral("EXIT %1: %2").arg(QString::number(exitCode), why));
        m_exitCode = exitCode;
        return false;
    }

    // ---- The data folder ----

    bool ServerRun::claimFolder() {
        using Outcome = Fenosa::Claim::Outcome;
        const auto &folder = m_plan.folder;
        auto arguments = QCoreApplication::arguments();
        const Fenosa::PreviousCopy previousCopy(arguments);
#ifdef Q_OS_WIN
        m_invocation.arguments = arguments.mid(1);
#endif
        const auto claim = Fenosa::claimFolderHeadless(m_lock, folder.config, previousCopy, Fenosa::Neighbours::ofHeadless(folder));
        if (claim.outcome == Outcome::HandedOver) {
            return refuse(QStringLiteral("%1 is in use by an older FenOsa, which answered on its instance socket").arg(nativePath(folder)),
                          ExitCode::DataDirOwned);
        }
        if (claim.outcome != Outcome::Ours) {
            const auto owner = Fenosa::FolderLock::owner(folder.config).text();
            return refuse(QStringLiteral("%1 is in use by %2").arg(nativePath(folder), owner), ExitCode::DataDirOwned);
        }
        // The version with a window goes on without a lock. Here nobody would notice two programs at work in one folder.
        if (!m_lock.held()) {
            return refuse(QStringLiteral("%1: refusing to run without the data dir lock").arg(nativePath(folder)), ExitCode::Fatal);
        }
        Sys::HostPresence::Publish(folder.root.absolutePath());
        Service::NotifyStartProgress();
        return true;
    }

    bool ServerRun::openChannel() {
        QString problem;
        auto channel = Headless::openChannel(m_plan.folder.root, problem);
        if (!channel) {
            if (!problem.isEmpty()) return refuse(problem, ExitCode::Fatal);
            m_exitCode = ExitCode::Fatal;
            return false;
        }
        answerVisitors(*channel, [bootMs = m_plan.bootMs] {
            const auto *runtime = Runtime::current();
            return runtime != nullptr ? runtime->health() : Status::healthOfStart(bootMs);
        });
        // The first to hear of it: after this the log is closed, and the session counts as ended properly.
        QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, channel.get(), [channel = channel.get()] {
            channel->close();
            Logging::Shutdown();
        });
        m_channel = std::move(channel);
        return true;
    }

    bool ServerRun::catchStops() {
#ifdef Q_OS_UNIX
        m_signals.emplace(m_predecessor.hadTerminal(), m_invocation.parentPid);
        if (!m_signals->collect()) return refuse(QStringLiteral("could not create the signal pipe"), ExitCode::Fatal);
#endif
#ifdef Q_OS_WIN
        // A service hears of it from Windows itself.
        if (!m_plan.options.service) Service::InstallShutdownSignals(onSessionEnd);
#endif
        return true;
    }

    // ---- The log and the database ----

    void ServerRun::beginLog() {
        Fenosa::startLog(m_plan.folder);
        LOG_INFO(firstLine());
        // Already in the file. The console and the journal should have it, too.
        if (Logging::PreviousSessionCrashed()) {
            LOG_WARN(QStringLiteral("the previous session did not shut down cleanly (a crash, kill -9 or power loss); HEALTH reports previous_crash"));
        }
    }

    QString ServerRun::firstLine() const {
        const auto &options = m_plan.options;
        QStringList parts{
            QStringLiteral("FenOsa " FENOSA_VERSION " headless"),
            QStringLiteral("PID ") + QString::number(QCoreApplication::applicationPid()),
            QStringLiteral("started by ") + options.startedBy,
            QStringLiteral("data dir %1 (%2)").arg(nativePath(m_plan.folder), m_plan.folderSource),
            QStringLiteral("restart mode %1 (%2)").arg(nameOf(m_plan.restart.mode), m_plan.restart.why),
            options.resume ? QStringLiteral("resume on") : QStringLiteral("resume off"),
        };
        if (options.killSwitchOff) parts << QStringLiteral("kill switch overridden");
        parts << describeApi(m_plan.api);
        return parts.join(QStringLiteral(", "));
    }

    bool ServerRun::openFolder() {
        if (Service::NotifyEnabled()) {
            Service::NotifyExtendTimeout(timeToOpen.count());
            // After a restart in place the watchdog is still running, and nobody has fed it since. Otherwise it has not begun,
            // and feeding it now would only start it.
            if (m_predecessor.exists() && Service::WatchdogUsec() > 0) Service::NotifyWatchdog();
        }
        try {
            Fenosa::openFolder(m_plan.folder, m_plan.options.debug ? QStringList{QStringLiteral("-debug")} : QStringList());
        } catch (const std::exception &problem) {
            const auto failure = OpenFailure::of(problem, m_plan.folder.config);
            return giveUp(failure.text, failure.exitCode);
        }
        Service::NotifyStartProgress();
        return true;
    }

    // ---- The engine ----

    void ServerRun::prepareEngine() {
        Fenosa::useBundledPlugins();
        Fenosa::startCoreThread();
        m_listener.prepareKey(m_plan.api, m_plan.folder.config);
        API::defaultClient = new API::Client();
#ifdef Q_OS_WIN
        const auto source = m_plan.options.service ? QStringLiteral("service stop")
                                                   : QStringLiteral("stop request (Ctrl+C, closing the console, signing out or taskkill)");
        Service::SetStopHandler([source](Service::StopKind kind) {
            auto *runtime = Runtime::current();
            if (runtime == nullptr) return;
            if (kind == Service::StopKind::Fast) return runtime->exits().stopFast(source);
            runtime->exits().stop(source);
        });
#endif
        // Ctrl+C in the terminal is for us. The core hears of the end from us.
        Sys::ChildGroup::Use();
    }

    bool ServerRun::startListener() {
        const auto &options = m_plan.options;
        auto *engine = Engine::EngineHost::create(Engine::RuntimeOptions::Headless(options.resume, options.killSwitchOff));
        m_runtime = std::make_unique<Runtime>(engine, m_listener, m_plan.folder.config, m_plan.bootMs, m_plan.restart.mode == RestartMode::Exec);
        const auto start = m_listener.start();
        if (start == ApiListener::Start::Hopeless) return giveUp(QStringLiteral("the FenOsa API listener could not start"), ExitCode::Config);
        m_apiComesLater = start == ApiListener::Start::Later;
        if (!m_apiComesLater) m_runtime->status().done(Status::Api);
        return true;
    }

    bool ServerRun::startEngine() {
        auto *engine = Engine::host();
        engine->init(m_runtime->policy(), nullptr, m_runtime->beginBoot(m_plan.options.resume));
        m_engine = engine;
        if (engine->supervisor()->state() == Engine::CoreState::ListenFailed) {
            return giveUp(QStringLiteral("the core IPC listener could not start"), ExitCode::Fatal);
        }
        Service::NotifyStartProgress();
        Configs::dataManager->RunDeferredMaintenance();
        Sys::KillSwitch::instance()->whenSettled(m_runtime.get(), [status = &m_runtime->status()](bool) { status->done(Status::KillSwitch); });
        return true;
    }

    // ---- The main loop ----

    void ServerRun::enterLoop() {
        m_runtime->beforeLoop();
        m_listener.follow([status = &m_runtime->status()] { status->done(Status::Api); },
                          [exits = &m_runtime->exits()](int exitCode) {
                              exits->request(exitCode, exitCode == ExitCode::Config
                                                           ? QStringLiteral("the FenOsa API listener could not start")
                                                           : QStringLiteral("the FenOsa API listen address never became available"));
                          });
        handleStops();
        m_started = true;
        if (m_predecessor.takeReload()) m_runtime->service().inheritReload();
    }

    // Those that have come in during the start are judged now. Before that there was no loop to end.
    void ServerRun::handleStops() {
#ifdef Q_OS_UNIX
        m_signals->handleWith(m_runtime->exits());
#endif
#ifdef Q_OS_WIN
        Service::ArmStopHandler();
#endif
    }

    int ServerRun::leaveLoop(int loopResult) {
        // Somebody has called quit() without taking the engine down.
        if (!Fenosa::leaving()) {
            LOG_WARN(QStringLiteral("the event loop ended without a shutdown; shutting down now"));
            m_engine->shutdown(false);
        }
#ifdef Q_OS_WIN
        Service::SignalShutdownComplete();
#endif
        int code = m_runtime->exits().codeOr(loopResult);
        if (code == ExitCode::Restart && m_plan.restart.mode == RestartMode::Exec) code = restart();
        // Still here, although the service manager may have been told of a restart.
        m_runtime->service().giveUpReload();
        return code;
    }

    int ServerRun::restart() {
#ifdef Q_OS_UNIX
        const LastWords lastWords{
            .keepsRestarting = m_plan.options.restart == RestartMode::Auto,
            .hadTerminal = m_signals->canHangUp(),
            .reloading = m_runtime->service().reloading(),
        };
        return startAgain(m_invocation, lastWords, *m_signals, m_runtime->exits(), m_lock);
#else
        return startAgain(m_invocation, m_runtime->exits());
#endif
    }
} // namespace Headless
