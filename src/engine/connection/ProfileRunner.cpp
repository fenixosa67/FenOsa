// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/connection/ProfileRunner.h"

#include "include/api/RPC.h"
#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/configs/ConfigBuild.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/Profile.h"
#include "include/engine/EnginePolicy.h"
#include "include/engine/EngineText.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/autoselector/AutoSelectorController.h"
#include "include/engine/connection/OrderedWork.h"
#include "include/engine/connection/RunState.h"
#include "include/engine/connection/TunAccess.h"
#include "include/engine/services/StatsService.h"
#include "include/engine/supervisor/CoreSupervisor.h"
#include "include/engine/tests/TestRunner.h"
#include "include/engine/vpn/VpnAuthController.h"
#include "include/engine/vpn/VpnEndpoints.h"
#include "include/session/Running.h"
#include "include/sys/KillSwitch.hpp"

#include <QCoreApplication>
#include <QEventLoop>
#include <QPointer>
#include <QThread>

#include <utility>

namespace Engine {
    namespace {
        using Configs::Settings;

        constexpr int coreRestartMs = 15000;
        constexpr int slowStartMs = 10000;
        // Windows spends 15 s on the adapter that an earlier session left behind before it gives up. A restart of the program
        // during that time would leave another one.
        constexpr int slowTunStartMsOnWindows = 20000;
        constexpr int slowStopMs = 5000;

        bool isEnding() {
            return Settings().prepare_exit;
        }

        void runAll(const QList<std::function<void()>> &callbacks) {
            for (const auto &callback : callbacks) callback();
        }

        QString appTitle() {
            return QStringLiteral("FenOsa");
        }

        int patienceForStart([[maybe_unused]] bool withTun) {
#ifdef Q_OS_WIN
            if (withTun) return slowTunStartMsOnWindows;
#endif
            return slowStartMs;
        }
    }

    ProfileRunner::ProfileRunner(std::shared_ptr<RunState> state, const PolicyRef &policy, CoreSupervisor *core, StatsService *stats,
                                 const RuntimeOptions &options, std::function<void(bool enable)> applySystemProxy, QObject *parent)
        : QObject(parent), m_state(std::move(state)), m_policy(policy), m_core(core), m_stats(stats), m_options(options),
          m_applySystemProxy(std::move(applySystemProxy)) {
    }

    void ProfileRunner::attach(TestRunner *tests, AutoSelectorController *autoSelector, VpnAuthController *vpnAuth) {
        m_tests = tests;
        m_autoSelector = autoSelector;
        m_vpnAuth = vpnAuth;
    }

    ConnectionState ProfileRunner::connectionState() const {
        if (m_starting) return ConnectionState::Connecting;
        if (m_stopping) return ConnectionState::Stopping;
        return m_state->running() != nullptr ? ConnectionState::Running : ConnectionState::Idle;
    }

    void ProfileRunner::publishState() {
        ENGINE_CHECK_MAIN_THREAD();
        const auto state = connectionState();
        if (std::exchange(m_published, state) != state) emit connectionStateChanged(state);
    }

    // ---- Starting

    void ProfileRunner::start(const StartRequest &request) {
        ENGINE_CHECK_MAIN_THREAD();
        const quint64 intent = ++m_intent;
        if (isEnding()) return report(request, StartOutcome::Exiting);
        const auto profile = request.profileId < 0 ? nullptr : Configs::dataManager->profilesRepo->GetProfile(request.profileId);
        if (profile == nullptr) return report(request, StartOutcome::NotFound);
        m_lastTarget = profile->id;
        const auto group = Configs::dataManager->groupsRepo->GetGroup(profile->gid);
        if (group == nullptr || group->archive) return report(request, StartOutcome::GroupUnavailable);
        if (!killSwitchLets(request, profile)) return;
        if (const auto why = whyBusy(); !why.isEmpty()) return refuseAsBusy(request, why);

        emit startDispatching(request.serial, request.profileId);

        // An auto-selector may first have to find out which of its servers answer, and then comes back here.
        const auto wanted = [this, intent] { return intent == m_intent; };
        const auto goOn = [this, request, wanted] {
            if (wanted()) start(request);
            else report(request, StartOutcome::Superseded);
        };
        if (m_autoSelector->rankBeforeStart(profile, request.interactive, wanted, goOn)) return;

        if (const auto why = whyBusy(); !why.isEmpty()) return refuseAsBusy(request, why);
        build({.request = request, .profile = profile, .intent = intent});
    }

    bool ProfileRunner::restart(int profileId, bool interactive, quint64 serial) {
        if (profileId < 0) return false;
        start({profileId, interactive, serial});
        return true;
    }

    bool ProfileRunner::killSwitchLets(const StartRequest &request, const std::shared_ptr<Configs::Profile> &profile) {
        using State = Sys::KillSwitch::State;
        auto *killSwitch = Sys::KillSwitch::instance();
        if (killSwitch->state() == State::Arming) {
            park(m_waitsForKillSwitch, request);
            // Asked once, however many starts come and go meanwhile.
            if (std::exchange(m_askedKillSwitch, true)) return false;
            killSwitch->whenSettled(this, [this](bool) {
                m_askedKillSwitch = false;
                if (const auto parked = std::exchange(m_waitsForKillSwitch, std::nullopt)) start(*parked);
            });
            return false;
        }
        if (!killSwitch->allowsStart()) {
            const QString name = profile->outbound->titleWithType();
            LogForUser(killSwitch->failedForIdentity()
                            ? QStringLiteral("[Kill switch] Not starting %1: profiles are refused while the core cannot adopt the "
                                             "kill-switch group (the kill switch keeps blocking).").arg(name)
                            : EngineText::tr("[Kill switch] Not starting %1: the kill switch is not active.").arg(name));
            report(request, StartOutcome::KillSwitchInactive, killSwitch->failureText());
            if (request.interactive) m_policy->killSwitchProblem();
            return false;
        }
        const bool armedAgainstCore = killSwitch->state() == State::Armed && m_core->runningWithoutGuardIdentity();
        if (!m_guardRestart.hasExpired() || armedAgainstCore) {
            leaveToCore(request, CoreIs::NotLetThrough);
            return false;
        }
        return true;
    }

    QString ProfileRunner::whyBusy() const {
        if (m_starting) return EngineText::tr("Another profile is starting...");
        if (m_stopping) return EngineText::tr("Another profile is stopping...");
        return {};
    }

    void ProfileRunner::build(Start start) {
        m_starting = true;
        start.builtAt = m_hints.now();
        publishState();
        emit busyChanged();
        runOnNewThread([this, start]() mutable {
            start.config = Configs::BuildSingBoxConfig(start.profile);
            QMetaObject::invokeMethod(this, [this, start] { launch(start); }, Qt::QueuedConnection);
        });
    }

    void ProfileRunner::launch(const Start &start) {
        ENGINE_CHECK_MAIN_THREAD();
        const auto &request = start.request;
        const auto &config = *start.config;

        // Things may have changed during the build. The start ends before it is reported, as a stop may have waited for that.
        const bool ending = isEnding();
        if (ending || (m_held && m_held->byUser)) {
            endStart();
            return report(request, ending ? StartOutcome::Exiting : StartOutcome::Superseded);
        }
        if (!config.error.isEmpty()) {
            endStart();
            return refuse(request, StartOutcome::BuildFailed, EngineText::tr("BuildConfig return error"), config.error);
        }
        // Only the stop after a crash does not wait for the end of a start.
        if (m_stopping) {
            endStart();
            return refuseAsBusy(request, EngineText::tr("Another profile is stopping..."));
        }
        if (m_core->awaitingCoreStarted()) {
            endStart();
            return leaveToCore(request, CoreIs::AboutToTell);
        }
        if (!Settings().core_running) {
            endStart();
            if (!m_core->canStartCore()) return refuse(request, StartOutcome::CoreUnavailable, appTitle(), m_core->lastFailure());
            return leaveToCore(request, m_core->state() == CoreState::Starting ? CoreIs::Starting : CoreIs::Deaf);
        }

        if (m_options.headless && Settings().spmode_vpn) TunAccess::WarnAboutApiClients();
        const auto notice = request.interactive
                                ? m_policy->slowOperation(SlowOperationKind::Start, patienceForStart(!config.tunIPv4CIDR.isEmpty()))
                                : SlowOperation();
        // Before the start in the ordered work, so the previous profile is down by then.
        if (m_state->running() != nullptr) {
            beginStop({.manual = true, .interactive = request.interactive, .keepIntent = true}, true, {});
        }

        OrderedWork::Post([this, start, notice] {
            const QString name = start.profile->outbound->titleWithType();
            LogForUser(">>>>>>>> " + EngineText::tr("Starting profile %1").arg(name));
            CoreRun::Launch job{.profile = start.profile, .config = start.config, .interactive = start.request.interactive};
            if (m_options.geoAutoDownload) {
                job.geoFilesInstalled = [this, id = start.profile->id, intent = start.intent] { startAgainWithGeoFiles(id, intent); };
            }
            const auto launched = CoreRun::Start(job, m_policy);
            if (launched.outcome == StartOutcome::Started) {
                takeOver(start);
            } else {
                if (!start.request.interactive && !launched.error.isEmpty()) LogForUser(launched.error);
                LogForUser("<<<<<<<< " + EngineText::tr("Failed to start profile %1").arg(name));
            }
            runOnUiThread([this, start, launched, notice] {
                notice.dismiss();
                finishStart(start, launched);
            });
        });
    }

    // In the ordered work, right after the core has accepted it: a crash from now on has to find a running profile.
    void ProfileRunner::takeOver(const Start &start) {
        const auto &config = *start.config;
        m_stats->beginRun(config.chainGroups);
        m_autoSelector->noteBuilt(start.profile, config.autoSelectors);
        m_state->setResumeTarget(start.profile->id, true);
        Stats::SetVpnEndpointProfiles(config.vpnEndpointProfiles);
        m_stats->setOutboundNames(config.outboundNames);
        Session::SetRunning({config.involvedProfiles, config.routeId,
                             {config.routeRuleOrigins, config.outboundNames, config.vpnEndpointProfiles}});
        m_state->setRunning(start.profile, !config.tunIPv4CIDR.isEmpty());
        if (Settings().spmode_system_proxy) m_applySystemProxy(true);
    }

    void ProfileRunner::finishStart(const Start &start, const CoreRun::Launched &launched) {
        const bool started = launched.outcome == StartOutcome::Started;
        if (started) {
            m_geoRetried = Configs::NoProfileId;
            if (m_hints.forgetUntil(start.builtAt)) emit restartReasonsChanged();
            m_vpnAuth->noteRunStarted();
            emit statusChanged();
            emit profileRowsChanged({start.profile->id});
        }
        report(start.request, launched.outcome, launched.error);
        endStart();
        if (started) return;
        forgetRestartHints();
        if (start.request.interactive) tellWhyNotStarted(start, launched);
    }

    void ProfileRunner::tellWhyNotStarted(const Start &start, const CoreRun::Launched &launched) {
        const QPointer<ProfileRunner> self(this);
        switch (launched.outcome) {
            case StartOutcome::ExtraCoreBlocked:
                if (Sys::KillSwitch::instance()->state() == Sys::KillSwitch::State::Failed) m_policy->killSwitchProblem();
                else m_policy->extraCoreNotPermitted();
                break;
            case StartOutcome::StrictRouteUnavailable:
                m_policy->strictRouteUnavailable(launched.error);
                break;
            case StartOutcome::TunFailed:
                if (launched.error.contains(QLatin1String("open existing adapter"))) {
                    m_policy->offerLeftoverTunAdapterRetry(launched.error, [self, id = start.profile->id](bool again) {
                        if (again && self && !isEnding() && self->connectionState() == ConnectionState::Idle) self->start({id});
                    });
                } else {
                    m_policy->offerCoreReset(launched.error, [self](bool reset) {
                        if (reset && self) self->m_core->resetCore();
                    });
                }
                break;
            case StartOutcome::StartFailed:
                m_policy->startFailed(start.request, launched.outcome, QStringLiteral("LoadConfig return error"), launched.error);
                break;
            default: // missing geo files have asked already, and a silent core is the supervisor's business
                break;
        }
    }

    void ProfileRunner::endStart() {
        ENGINE_CHECK_MAIN_THREAD();
        m_starting = false;
        // First, so what is seen from outside goes from connecting straight to stopping.
        if (const auto held = std::exchange(m_held, std::nullopt)) decideStop(held->options, held->done);
        publishState();
        emit busyChanged();
    }

    // Once for a profile: files that are still missing after a download will not come with another one.
    void ProfileRunner::startAgainWithGeoFiles(int profileId, quint64 intent) {
        ENGINE_CHECK_MAIN_THREAD();
        if (intent != m_intent || std::exchange(m_geoRetried, profileId) == profileId) return;
        if (isEnding() || connectionState() != ConnectionState::Idle || m_lastTarget != profileId) return;
        LogForUser(QStringLiteral("Geo assets installed; starting profile %1 again.").arg(profileId));
        start({profileId, false});
    }

    void ProfileRunner::report(const StartRequest &request, StartOutcome outcome, const QString &error) {
        emit startFinished(request.serial, request.profileId, outcome, error);
    }

    void ProfileRunner::refuse(const StartRequest &request, StartOutcome outcome, const QString &title, const QString &error) {
        report(request, outcome, error);
        if (request.interactive) m_policy->startFailed(request, outcome, title, error);
        else LogForUser(title + ": " + error);
    }

    void ProfileRunner::refuseAsBusy(const StartRequest &request, const QString &why) {
        refuse(request, StartOutcome::Busy, appTitle(), why);
    }

    // ---- Starts that wait

    void ProfileRunner::park(std::optional<StartRequest> &place, const std::optional<StartRequest> &request) {
        if (const auto before = std::exchange(place, request)) report(*before, StartOutcome::Superseded);
    }

    void ProfileRunner::leaveToCore(const StartRequest &request, CoreIs core) {
        const bool any = request.profileId >= 0; // the kill switch restarts the core also with nothing to start
        if (!wakeCore(request.profileId, core)) {
            if (any) report(request, StartOutcome::CoreUnavailable, m_core->lastFailure());
            return;
        }
        if (core == CoreIs::YetToBeStarted) m_launchSerial = request.serial;
        park(m_waitsForCore, any ? std::optional(request) : std::nullopt);
        if (core != CoreIs::NotLetThrough || !m_guardRestart.hasExpired()) return;
        m_guardRestart.setRemainingTime(coreRestartMs);
        LogForUser(EngineText::tr("[Kill switch] Restarting the core so that its own traffic passes the kill switch..."));
        m_core->restartForGuard();
    }

    bool ProfileRunner::wakeCore(int profileId, CoreIs core) {
        switch (core) {
            case CoreIs::AboutToTell:
            case CoreIs::NotLetThrough:
                return m_core->setStartWhenUp(profileId);
            case CoreIs::Starting:
                return m_core->deferToStartingCore(profileId);
            case CoreIs::Deaf:
                if (!m_core->restartNotListening(profileId)) return false;
                LogForUser(EngineText::tr("Try to start the config, but the core has not listened to the RPC port, so restart it..."));
                return true;
            case CoreIs::YetToBeStarted: // whoever starts it tells it the profile
                return true;
        }
        return false;
    }

    void ProfileRunner::startWithCore(const StartRequest &request) {
        ENGINE_CHECK_MAIN_THREAD();
        leaveToCore(request, CoreIs::YetToBeStarted);
    }

    void ProfileRunner::startAfterCore(int profileId, const QString &whyNoTun) {
        const auto parked = std::exchange(m_waitsForCore, std::nullopt);
        const quint64 launchSerial = std::exchange(m_launchSerial, 0);
        const bool isParked = parked && parked->profileId == profileId;
        if (parked && !isParked) report(*parked, StartOutcome::Superseded);
        if (profileId < 0) return;

        const auto request = isParked ? *parked : StartRequest{.profileId = profileId, .interactive = false};
        // Without its Tun the profile of the launch would leave the computer's traffic outside the VPN. Starts that somebody
        // asked for since, and the return after a crash, know that Tun is off.
        const bool cameWithLaunch = request.serial != 0 && request.serial == launchSerial;
        if (whyNoTun.isEmpty() || !cameWithLaunch) return start(request);
        const auto profile = Configs::dataManager->profilesRepo->GetProfile(profileId);
        LogForUser(QStringLiteral("[Tun] Not starting %1 without Tun; turn Tun off to run it proxy-only.")
                        .arg(profile != nullptr ? profile->outbound->titleWithType() : QString::number(profileId)));
        report(request, StartOutcome::TunFailed,
               QStringLiteral("Tun could not be restored (%1); the profile was not started without it.").arg(whyNoTun));
    }

    void ProfileRunner::coreGaveUp(const QString &reason) {
        m_guardRestart = {};
        if (const auto parked = std::exchange(m_waitsForCore, std::nullopt)) report(*parked, StartOutcome::CoreUnavailable, reason);
    }

    // A core that came up before the kill switch is not let through by it.
    void ProfileRunner::killSwitchArmed() {
        if (!m_guardRestart.hasExpired() || !m_core->runningWithoutGuardIdentity()) return;
        StartRequest next{.profileId = m_state->resumeTarget(), .interactive = false};
        // A profile that was to start with this core starts with the next one.
        if (m_core->awaitingCoreStarted() && m_core->startWhenUp() >= 0) {
            const auto parked = std::exchange(m_waitsForCore, std::nullopt);
            next = parked ? *parked : StartRequest{.profileId = m_core->startWhenUp(), .interactive = false};
        }
        leaveToCore(next, CoreIs::NotLetThrough);
    }

    // The user wants nothing to run: neither what runs, nor what waits, nor what a restarted core would bring back.
    void ProfileRunner::callOffStarts() {
        m_state->setResumeTarget(Configs::NoProfileId, true);
        park(m_waitsForKillSwitch, std::nullopt);
        park(m_waitsForCore, std::nullopt);
        m_core->cancelResume();
    }

    // ---- Stopping

    void ProfileRunner::stop(const StopOptions &options) {
        if (options.manual && !options.keepIntent) ++m_intent;
        const auto *app = QCoreApplication::instance();
        if (app == nullptr) return;
        if (!options.block) {
            QMetaObject::invokeMethod(this, [this, options] { decideStop(options, {}); }); // at once on the main thread
            return;
        }

        const bool onMainThread = QThread::currentThread() == app->thread();
        QEventLoop loop;
        const auto finished = std::make_shared<bool>(false); // main thread
        QMetaObject::invokeMethod(this, [this, options, finished, waiting = QPointer(&loop)] {
            decideStop(options, {[finished, waiting] {
                *finished = true;
                if (waiting) QMetaObject::invokeMethod(waiting.data(), &QEventLoop::quit, Qt::QueuedConnection);
            }});
        });
        // Another thread always waits for the signal: until it has come, the loop has to be there for it.
        if (!onMainThread || !*finished) loop.exec();
    }

    void ProfileRunner::decideStop(const StopOptions &options, const Callbacks &done) {
        const bool byUser = options.manual && !options.keepIntent && !options.crash;
        // After a crash and at the end of the program nobody waits for what somebody else asks of the core.
        const bool canWait = !options.crash && !isEnding();
        if (canWait && m_starting && (byUser || options.block)) return holdStop(options, done, byUser);
        // Also with nothing running: a profile may be waiting for its crashed core to come back.
        if (byUser) callOffStarts();
        if (m_state->running() == nullptr) return runAll(done);
        if (!m_stopping) return beginStop(options, false, done);
        if (canWait) m_stopWaiters += done;
        else runAll(done);
    }

    void ProfileRunner::holdStop(const StopOptions &options, const Callbacks &done, bool byUser) {
        const bool isFirst = !m_held.has_value();
        if (isFirst) m_held = HeldStop{.options = options};
        m_held->options.manual |= options.manual;
        m_held->options.interactive |= options.interactive;
        m_held->byUser |= byUser;
        m_held->done += done;
        if (byUser) callOffStarts();
        if (!isFirst) return;
        LogForUser(EngineText::tr("Stop requested; the profile stops once its start finishes."));
        emit busyChanged();
    }

    void ProfileRunner::beginStop(const StopOptions &options, bool switching, const Callbacks &done) {
        ENGINE_CHECK_MAIN_THREAD();
        const int id = m_state->running()->id;
        m_stopping = true;
        m_stopWaiters = done;
        // Not only when it is down: a core that dies on the way there would bring the profile back.
        if (options.manual) m_state->setResumeTarget(Configs::NoProfileId, true);
        m_stats->clearConnectionList();
        publishState();
        emit busyChanged();
        m_autoSelector->noteStopped();
        const auto notice = options.interactive ? m_policy->slowOperation(SlowOperationKind::Stop, slowStopMs) : SlowOperation();

        OrderedWork::Post([this, id, options, switching, notice] {
            m_stats->endRun();
            if (const auto profile = m_state->running()) {
                LogForUser(">>>>>>>> " + EngineText::tr("Stopping profile %1").arg(profile->outbound->titleWithType()));
            }
            if (!takeDown(options, [notice] { notice.dismiss(); })) {
                LogForUser("<<<<<<<< " + EngineText::tr("Failed to stop, please restart the program."));
            }
            Session::ClearRunning();
            m_stats->setOutboundNames({});
            m_state->clearRunning();
            OrderedWork::OnMainThread([this, id, options, switching, notice] {
                notice.dismiss();
                finishStop(id, options.manual, switching);
            });
        });
    }

    bool ProfileRunner::takeDown(const StopOptions &options, const std::function<void()> &answered) {
        if (!options.skipTests && m_tests->isTestingCurrent()) {
            bool ok = false;
            API::defaultClient->StopTests(&ok);
            if (!ok) LogForUser(QStringLiteral("Failed to stop profile tests!"));
        }
        if (!options.crash) {
            const auto stopped = CoreRun::Stop(options.rpcTimeoutMs);
            runOnUiThread(answered); // before the message below: the notice would be on top of it
            if (!stopped.error.isEmpty()) {
                if (options.interactive) runOnUiThread([this, stopped] { m_policy->stopFailed(stopped.error); });
                else LogForUser(EngineText::tr("Stop return error") + ": " + stopped.error);
            }
            if (!stopped.ok) return false;
        }
        if (Settings().spmode_system_proxy) m_applySystemProxy(false);
        return true;
    }

    void ProfileRunner::finishStop(int profileId, bool manual, bool switching) {
        m_stopping = false;
        if (!switching) forgetRestartHints(); // else the start decides about them
        m_vpnAuth->noteRunStopped(profileId, manual, switching);
        publishState();
        emit statusChanged();
        emit profileRowsChanged({profileId});
        const auto waiters = std::exchange(m_stopWaiters, {});
        emit stopFinished(profileId);
        runAll(waiters);
    }

    // ---- Restart to apply

    void ProfileRunner::noteRestartNeeded(RestartReason reason) {
        ENGINE_CHECK_MAIN_THREAD();
        // A start under way may have read the settings before this change.
        if (m_state->resumeTarget() < 0 && !m_starting) return;
        if (m_hints.note(reason)) emit restartReasonsChanged();
    }

    void ProfileRunner::forgetRestartHints() {
        if (m_hints.forget()) emit restartReasonsChanged();
    }
}
