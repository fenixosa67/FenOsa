// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/EngineHost.h"

#include <algorithm>
#include <utility>

#include "include/api/remote/Overlay.hpp"
#include "include/api/remote/Router.hpp"
#include "include/api/remote/Server.hpp"
#include "include/base/Base.h"
#include "include/base/Log.h"
#include "include/configs/generate.h"
#include "include/subscription/GroupUpdater.h"
#include "include/routing/RemoteRoutes.h"
#include "include/database/Choices.h"
#include "include/database/DatabaseManager.h"
#include "include/database/SettingsSchema.h"
#include "include/device/Device.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/EngineText.h"
#include "include/engine/Lifecycle.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/app/ExitController.h"
#include "include/engine/autoselector/AutoSelectorController.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/connection/RunState.h"
#include "include/engine/headless/Policy.h"
#include "include/engine/services/AssetUpdates.h"
#include "include/engine/services/ProfileService.h"
#include "include/engine/services/StatsService.h"
#include "include/engine/supervisor/CoreSupervisor.h"
#include "include/engine/tests/TestObserver.h"
#include "include/engine/tests/TestRunner.h"
#include "include/engine/vpn/VpnAuthController.h"
#include "include/schedule/JobClock.h"
#include "include/schedule/JobScheduler.h"
#include "include/sys/AutoRun.hpp"
#include "include/sys/KillSwitch.hpp"

namespace Engine {
    namespace {
        // Routing profiles are not updated more often than this; a smaller number in the settings switches the updates off.
        constexpr int kLeastRouteMinutes = 30;

        EngineHost *theHost = nullptr;
        Headless::Policy noWindow;
        TestObserver noObserver;

        Configs::SettingsRepo &settings() { return *Configs::dataManager->settingsRepo; }
        Sys::KillSwitch &killSwitch() { return *Sys::KillSwitch::instance(); }
    } // namespace

    EngineHost *host() {
        return theHost;
    }

    EngineHost *EngineHost::create(const RuntimeOptions &options) {
        ENGINE_CHECK_MAIN_THREAD();
        if (theHost != nullptr) {
            LOG_WARN(QStringLiteral("EngineHost::create() called again; keeping the existing host"));
            return theHost;
        }
        // These belong to the thread that first asks for them, and that has to be this one.
        Sys::KillSwitch::instance();
        Subscription::updater();
        EngineEvents::instance();
        AssetUpdates::SetUnattendedFetch(options.geoAutoDownload);

        theHost = new EngineHost(options);
        theHost->connectParts();
        theHost->followSubscriptions();
        theHost->announceChanges();
        runOnNewThread([] { Device::Details(); }); // slow on some computers, so asked for in advance
        theHost->planJobs();
        theHost->answerApi();
        return theHost;
    }

    EngineHost::EngineHost(const RuntimeOptions &options)
        : m_options(options), m_policy(&noWindow), m_observer(&noObserver),
          m_stats(new StatsService(this)),
          m_core(new CoreSupervisor(this)),
          m_connection(new ConnectionManager(m_policy, m_core, m_stats, m_options, this)),
          m_vpnAuth(new VpnAuthController(m_policy, this, this)),
          m_tests(new TestRunner(m_policy, m_observer, [connection = m_connection] { return connection->runningSnapshot(); })),
          m_autoSelector(new AutoSelectorController(this, m_tests)),
          m_exit(new ExitController(m_policy, m_connection, m_core, this)),
          m_jobs(new Fenosa::Schedule::JobScheduler(this)),
          m_router(new RemoteApi::Router(this, this)) {
        if (m_options.headless) m_exit->setShutdownOptions(ShutdownOptions::Headless());
    }

    // ---- Connecting the parts

    void EngineHost::connectParts() {
        m_connection->attach(m_tests, m_autoSelector, m_vpnAuth);
        connect(m_connection, &ConnectionManager::startFinished, this, &EngineControl::startFinished, Qt::DirectConnection);
        connect(m_connection, &ConnectionManager::stopFinished, this, &EngineControl::stopFinished, Qt::DirectConnection);
        connect(m_connection, &ConnectionManager::connectionStateChanged, this, &EngineControl::connectionStateChanged, Qt::DirectConnection);
        connect(m_core, &CoreSupervisor::rpcConnected, m_stats, &StatsService::startLoops);
        connect(m_core, &CoreSupervisor::rpcConnected, m_autoSelector, &AutoSelectorController::startMonitorLoop);

        // For code below the engine, which knows nothing of it.
        Lifecycle::SetStopHandler([connection = m_connection](bool crash, bool block, bool manual, bool interactive) {
            connection->stop({.crash = crash, .block = block, .manual = manual, .interactive = interactive});
        });
        const auto state = m_connection->state();
        Lifecycle::SetStateHooks({
            .resumeTarget = [state] { return state->resumeTarget(); },
            .setResumeTarget = [state](int id, bool persist) { state->setResumeTarget(id, persist); },
            .clearResumeTargetIf = [state](int id, bool persist) { return state->clearResumeTargetIf(id, persist); },
            .runningId = [state] {
                const auto running = state->running();
                return running != nullptr ? running->id : Configs::NoProfileId;
            },
        });

        connect(EngineEvents::instance(), &EngineEvents::routingRestartNeeded, this, [this] { noteRestartNeeded(RestartReason::Routing); });
    }

    void EngineHost::followSubscriptions() {
        auto *updater = Subscription::updater();
        using Done = Subscription::GroupUpdater::Finish;
        updater->SetUrlTester([this](const QList<int> &ids, bool interactive, const Done &done) { m_tests->queueUrlTests(ids, done, interactive); });
        updater->SetCountryTester([this](const QList<int> &ids, bool interactive, const Done &done) { m_tests->queueIpTests(ids, done, interactive); });

        const auto *events = EngineEvents::instance();
        connect(events, &EngineEvents::subscriptionFinished, this, [](int imported, bool quiet) {
            if (quiet) return;
            LogForUser(EngineText::tr("Imported %1 profile(s)").arg(imported));
        });
        // An update has replaced the server in use, and so has disconnected it. Unless the user was faster, go on with the new one.
        connect(events, &EngineEvents::subscriptionReplacedRunning, this, [this](int profileId) {
            if (connectionState() == ConnectionState::Idle) start({.profileId = profileId, .interactive = false});
        });
        // Only the first time: the core may come back after a crash, but the program has started once.
        connect(m_core, &CoreSupervisor::rpcConnected, this, [updater] { updater->CheckAutoUpdate(true); }, Qt::SingleShotConnection);
    }

    // Whoever follows the API is told which part to ask for again.
    void EngineHost::announceChanges() {
        using enum ChangeTopic;
        const auto announce = [this](ChangeTopics topics) { return [this, topics] { emit changed(topics); }; };

        connect(m_connection, &ConnectionManager::startFinished, this, announce(Status), Qt::DirectConnection);
        connect(m_connection, &ConnectionManager::stopFinished, this, announce(Status), Qt::DirectConnection);
        connect(m_connection, &ConnectionManager::connectionStateChanged, this, announce(Status));
        connect(m_connection, &ConnectionManager::statusChanged, this, announce(Status));
        connect(m_connection, &ConnectionManager::busyChanged, this, announce(Status));
        connect(m_connection, &ConnectionManager::restartReasonsChanged, this, announce(Status));
        connect(m_connection, &ConnectionManager::profileRowsChanged, this, announce(Status | Profiles));
        connect(m_core, &CoreSupervisor::stateChanged, this, announce(Status));
        connect(m_vpnAuth, &VpnAuthController::exitStateChanged, this, announce(Status));
        connect(&killSwitch(), &Sys::KillSwitch::stateChanged, this, announce(Status));
        connect(this, &EngineHost::statusChanged, this, announce(Status | Settings));
        connect(this, &EngineHost::testResultsCleared, this, announce(Profiles));

        const auto *events = EngineEvents::instance();
        connect(events, &EngineEvents::groupsChanged, this, announce(Groups | Profiles));
        connect(events, &EngineEvents::subscriptionNewGroup, this, announce(Groups | Profiles));
        connect(events, &EngineEvents::subscriptionFinished, this, announce(Groups | Profiles));
        connect(events, &EngineEvents::subscriptionGroupChanged, this, announce(Groups | Profiles));
        connect(events, &EngineEvents::profilesRemoved, this, announce(Groups | Profiles));
        connect(events, &EngineEvents::groupOrderChanged, this, announce(Profiles));
        connect(events, &EngineEvents::settingsChanged, this, announce(Status | Settings));
    }

    void EngineHost::planJobs() {
        connect(m_jobs, &Fenosa::Schedule::JobScheduler::jobStarted, this,
                [](const QString &title) { LogForUser(QObject::tr("Auto-update: running %1").arg(title)); });
        // Each subscription has times of its own, and the updater knows the next of them.
        m_jobs->add({
            .title = {},
            .nextRunAt = [](qint64) { return Subscription::updater()->NextAutoUpdate(); },
            .start = [](qint64) { Subscription::updater()->CheckAutoUpdate(); },
        });
        m_jobs->add({
            .title = EngineText::tr("routing profiles"),
            .nextRunAt = [](qint64 now) -> qint64 {
                const auto minutes = settings().route_auto_update;
                if (minutes < kLeastRouteMinutes) return -1;
                return Fenosa::Schedule::nextRun({settings().route_auto_update_last}, qint64(minutes) * 60, now);
            },
            .start = [](qint64 now) {
                // Noted before it is done: what fails now is tried again when it is due again, not all the time.
                settings().route_auto_update_last = now;
                settings().Save();
                Routing::UpdateAllFromWeb(true);
            },
        });
        m_jobs->start();
    }

    void EngineHost::answerApi() {
        RemoteApi::Server::instance()->setDispatcher([this](const RemoteApi::Request &request, const RemoteApi::Responder &respond) {
            // Were a server started now, nobody would start the core for it.
            if (m_ready) m_router->dispatch(request, respond);
            else respond(RemoteApi::Response::Error(503, "starting", "FenOsa is starting"));
        });
    }

    // ---- From start to end

    void EngineHost::init(EnginePolicy *policy, TestObserver *observer, std::optional<BootStart> bootStart) {
        ENGINE_CHECK_MAIN_THREAD();
        if (std::exchange(m_initialized, true)) {
            LOG_WARN(QStringLiteral("EngineHost::init() called again; ignored"));
            return;
        }
        m_policy.bind(policy);
        m_observer.bind(observer);

        if (settings().random_inbound_port) {
            settings().inbound_socks_port = MkPort(settings().inbound_address);
            emit statusChanged();
        }
        // If this fails, the user is told, and nothing below starts a core.
        m_core->listen();

        // The kill switch comes before the core, or the first connection would be made without its protection. It must know the
        // port of the API to let it through, so that is opened even earlier, though it does not serve anybody yet.
        m_connection->attachKillSwitch();
        if (m_options.headless) {
            killSwitch().setOverride(m_options.killSwitchOverride);
            if (m_options.killSwitchOverride && settings().kill_switch) {
                LOG_WARN(QStringLiteral("[Kill switch] kill_switch is on, but --no-kill-switch (FENOSA_KILL_SWITCH) keeps it off for this run; "
                                        "profiles stay refused until kill_switch is turned off"));
            }
        }
        RemoteApi::Server::instance()->applyAndWait(RemoteApi::EffectiveConfig().config);
        killSwitch().apply();

        int profile = settings().remember_enable ? std::max(settings().remember_id, -1) : -1;
        if (bootStart) {
            profile = bootStart->profileId;
            if (profile >= 0) m_connection->setBootStart({.profileId = profile, .interactive = false, .serial = bootStart->serial});
        }
        m_core->start(profile);
        m_ready = true;
    }

    void EngineHost::detachFrontEnd() {
        m_policy.bind(nullptr);
        m_observer.bind(nullptr);
    }

    void EngineHost::shutdown(bool interactive) {
        m_exit->shutdown(interactive);
    }

    bool EngineHost::requestExit(ExitReason reason) {
        return m_exit->requestExit(reason);
    }

    // ---- Settings and status

    void EngineHost::applySettingsEffects(const QStringList &changedKeys, quint32 effects, bool interactive) {
        ENGINE_CHECK_MAIN_THREAD();
        namespace Effect = Configs::SettingsSchema;
        const auto has = [effects](quint32 effect) { return (effects & effect) != 0; };
        const auto report = [](const QString &what, const QString &todo) { LogForUser(what + ": " + todo); };

        // The port itself was chosen before the settings were saved. The system still has the old one.
        const bool newPort = settings().random_inbound_port && changedKeys.contains(QStringLiteral("random_inbound_port"));
        if (newPort && settings().spmode_system_proxy) {
            for (const bool on : {false, true}) m_connection->setSystemProxy(on, {.interactive = interactive});
        }
        if (has(Effect::AutoRun)) AutoRun_FixTaskIfNeeded();
        if (has(Effect::Periodic)) m_jobs->checkNow();
        if (has(Effect::KillSwitch)) killSwitch().apply();
        if (has(Effect::RemoteApi)) RemoteApi::Server::instance()->apply(RemoteApi::EffectiveConfig().config);

        const bool tun = has(Effect::RestartTun) && settings().spmode_vpn;
        if (tun && interactive) m_policy->settingsNeedTunRestart();
        else if (tun) report(EngineText::tr("Tun Settings changed"), EngineText::tr("Restart Tun to take effect."));

        // Restarting the program does the rest as well. But the user may not want to, and then the new port still matters.
        const bool program = has(Effect::RestartProgram);
        if (newPort || (!program && (tun || has(Effect::RestartProfile)))) noteRestartNeeded(RestartReason::Settings);
        if (!program && has(Effect::RestartRouting)) noteRestartNeeded(RestartReason::Routing);
        emit statusChanged();

        if (!program) return;
        if (!interactive) report(EngineText::tr("Settings changed"), EngineText::tr("Restart the program to take effect."));
        else if (m_policy->confirmRestartProgram()) m_exit->requestExit(ExitReason::Restart, false);
    }

    QJsonObject EngineHost::statusJson() const {
        return m_router->statusJson();
    }

    // The worst thing first. With a window the user sees most of them, so there they are not reported.
    QString EngineHost::degradedReason() const {
        const bool headless = m_options.headless;
        if (headless && m_core->state() == CoreState::GaveUp) return QStringLiteral("core_gave_up");
        if (!settings().core_running) return QStringLiteral("core_unavailable");
        if (settings().kill_switch && killSwitch().state() == Sys::KillSwitch::State::Failed) return QStringLiteral("kill_switch_failed");
        if (!headless) return {};
        if (RemoteApi::EffectiveConfig().config.enabled &&
            RemoteApi::Server::instance()->lastResult().state != RemoteApi::ApplyResult::State::Listening) {
            return QStringLiteral("api_unavailable");
        }
        if (tunRestoreHeld()) return QStringLiteral("tun_unavailable");
        if (m_resumeSuppressed) return QStringLiteral("resume_suppressed");
        if (m_vpnAuth->authFailed()) return QStringLiteral("vpn_auth_failed");
        if (!m_vpnAuth->pendingChallenges().isEmpty()) return QStringLiteral("vpn_challenge_pending");
        return {};
    }

    bool EngineHost::systemProxySupported() const { return m_options.systemProxy; }
    bool EngineHost::resumesOnBoot() const { return m_options.resume && (m_options.headless || settings().remember_enable); }

    // ---- What the parts do

    ConnectionState EngineHost::connectionState() const { return m_connection->connectionState(); }
    std::shared_ptr<Configs::Profile> EngineHost::runningSnapshot() const { return m_connection->runningSnapshot(); }
    bool EngineHost::runningTun() const { return m_connection->runningTun(); }
    int EngineHost::resolveLastProfile() { return m_connection->resolveLastProfile(); }
    quint64 EngineHost::nextStartSerial() { return m_connection->nextStartSerial(); }
    void EngineHost::start(const StartRequest &request) { m_connection->start(request); }
    void EngineHost::stop(const StopOptions &options) { m_connection->stop(options); }
    bool EngineHost::setSystemProxy(bool enable, const ModeChange &change) { return m_connection->setSystemProxy(enable, change); }
    bool EngineHost::setTun(bool enable, const ModeChange &change) { return m_connection->setTun(enable, change); }
    bool EngineHost::chooseRoute(int id, bool interactive, quint64 serial) { return m_connection->chooseRoute(id, interactive, serial); }
    void EngineHost::noteRestartNeeded(RestartReason reason) { m_connection->noteRestartNeeded(reason); }
    bool EngineHost::restartPending() const { return m_connection->restartPending(); }
    bool EngineHost::tunPrivileged() { return m_connection->tunPrivileged(); }
    bool EngineHost::tunRestoreHeld() const { return m_connection->tunRestoreHeld(); }
    QString EngineHost::tunBlockedReason() { return m_connection->tunBlockedReason(); }

    std::optional<LiveRates> EngineHost::freshLiveRates(qint64 maxAgeMs) const {
        return runningSnapshot() != nullptr ? m_stats->freshLiveRates(maxAgeMs) : std::nullopt;
    }
    void EngineHost::watchConnections() { m_stats->watchConnections(); }
    ConnectionSnapshot EngineHost::connectionSnapshot() const { return m_stats->connectionSnapshot(); }
    void EngineHost::closeConnections(const QStringList &ids, const std::function<void(const ConnectionCloseResult &)> &done) {
        StatsService::closeConnections(ids, done);
    }

    bool EngineHost::testsRunning() { return m_tests->isRunning(); }
    bool EngineHost::testsStopRequested() const { return m_tests->stopRequested(); }
    void EngineHost::stopTests() { m_tests->stop(); }
    void EngineHost::queueUrlTests(const QList<int> &ids, const std::function<void()> &onFinished) {
        m_tests->queueUrlTests(ids, onFinished, false);
    }

    bool EngineHost::runTests(TestKind kind, const QList<int> &ids, const std::function<void()> &onFinished) {
        switch (kind) {
            case TestKind::Latency: return m_tests->runUrlTests(ids, onFinished, false);
            case TestKind::Ip: return m_tests->runIpTests(ids, onFinished, false);
            case TestKind::Speed: return m_tests->runSpeedTests(ids, false, onFinished, false);
        }
        return false;
    }

    int EngineHost::clearTestResults(const QList<int> &ids, std::optional<TestKind> kind) {
        QList<int> groups;
        const int cleared = ProfileService::ClearTestResults(ids, &groups, kind);
        if (cleared > 0) emit testResultsCleared(groups);
        return cleared;
    }
} // namespace Engine
