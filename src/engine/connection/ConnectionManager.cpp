// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/connection/ConnectionManager.h"

#include "include/base/Notice.h"
#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/Profile.h"
#include "include/engine/EnginePolicy.h"
#include "include/engine/EngineText.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/connection/ProfileRunner.h"
#include "include/engine/connection/RunState.h"
#include "include/engine/supervisor/CoreSupervisor.h"
#include "include/session/Core.h"
#include "include/session/Running.h"
#include "include/sys/KillSwitch.hpp"

#include <QTimer>

#include <utility>

namespace Engine {
    using Configs::Settings;

    ConnectionManager::ConnectionManager(const PolicyRef &policy, CoreSupervisor *core, StatsService *stats,
                                         const RuntimeOptions &options, QObject *parent)
        : QObject(parent), m_options(options), m_policy(policy), m_state(std::make_shared<RunState>()), m_tunAccess(options),
          m_runner(new ProfileRunner(m_state, policy, core, stats, options, [this](bool enable) { m_systemProxy.apply(enable); }, this)) {
        m_runner->setLastTarget(Settings().remember_id);

        const auto relay = [this](auto from, auto to) { connect(m_runner, from, this, to, Qt::DirectConnection); };
        relay(&ProfileRunner::startFinished, &ConnectionManager::startFinished);
        relay(&ProfileRunner::startDispatching, &ConnectionManager::startDispatching);
        relay(&ProfileRunner::stopFinished, &ConnectionManager::stopFinished);
        relay(&ProfileRunner::connectionStateChanged, [this](ConnectionState state) {
            m_tunAccess.forgetAnswer(); // our own Tun may have come or gone
            emit connectionStateChanged(state);
        });
        relay(&ProfileRunner::statusChanged, &ConnectionManager::statusChanged);
        relay(&ProfileRunner::busyChanged, &ConnectionManager::busyChanged);
        relay(&ProfileRunner::profileRowsChanged, &ConnectionManager::profileRowsChanged);
        relay(&ProfileRunner::restartReasonsChanged, &ConnectionManager::restartReasonsChanged);

        connect(core, &CoreSupervisor::coreStarted, this, &ConnectionManager::onCoreStarted);
        connect(core, &CoreSupervisor::coreGaveUp, m_runner, &ProfileRunner::coreGaveUp);
    }

    void ConnectionManager::attach(TestRunner *tests, AutoSelectorController *autoSelector, VpnAuthController *vpnAuth) {
        m_runner->attach(tests, autoSelector, vpnAuth);
    }

    void ConnectionManager::start(const StartRequest &request) {
        m_runner->start(request);
    }

    void ConnectionManager::setBootStart(const StartRequest &request) {
        m_runner->startWithCore(request);
    }

    void ConnectionManager::stop(const StopOptions &options) {
        m_runner->stop(options);
    }

    quint64 ConnectionManager::nextStartSerial() {
        return m_runner->nextSerial();
    }

    ConnectionState ConnectionManager::connectionState() const {
        return m_runner->connectionState();
    }

    std::shared_ptr<Configs::Profile> ConnectionManager::runningSnapshot() const {
        return m_state->running();
    }

    bool ConnectionManager::runningTun() const {
        return m_state->runningTun();
    }

    int ConnectionManager::lastProfileId() const {
        return m_runner->lastTarget();
    }

    int ConnectionManager::resolveLastProfile() const {
        for (const int id : {m_state->resumeTarget(), m_runner->lastTarget(), Settings().remember_id}) {
            if (id >= 0 && Configs::dataManager->profilesRepo->GetProfile(id) != nullptr) return id;
        }
        return Configs::NoProfileId;
    }

    // ---- The core is there

    void ConnectionManager::onCoreStarted(int profileId) {
        m_runner->coreArrived();
        // It may have been restarted with administrator rights, which the kill switch was missing too.
        if (auto *killSwitch = Sys::KillSwitch::instance(); killSwitch->failedForPrivileges()) killSwitch->apply();
        QString whyNoTun;
        if (m_options.headless) whyNoTun = restoreTunHeadless();
        else restoreModes();
        m_runner->startAfterCore(profileId, whyNoTun);
        emit statusChanged();
    }

    // As the user left them, and Tun also when the program was restarted to get the rights for it.
    void ConnectionManager::restoreModes() {
        auto &settings = Settings();
        if (settings.remember_enable && settings.remember_system_proxy) setSystemProxy(true, {.save = false});
        const bool restartedForTun = settings.flag_restart_tun_on;
        if (restartedForTun || (settings.remember_enable && settings.remember_tun)) setTun(true, {.save = restartedForTun});
        settings.flag_restart_tun_on = false;
    }

    QString ConnectionManager::restoreTunHeadless() {
        auto &settings = Settings();
        m_tunNotRestored = false;
        if (!settings.remember_tun && !settings.flag_restart_tun_on) return {};
        setTun(true, {.save = false, .interactive = false, .restart = false});
        settings.flag_restart_tun_on = false;
        if (settings.spmode_vpn || !m_options.tunRequired) return {};

        m_tunNotRestored = true;
        QString why = tunBlockedReason();
        if (why.isEmpty()) why = TunAccess::WhyCoreCannot(false);
        if (why.isEmpty()) why = QStringLiteral("the core lacks the privileges Tun needs");
        LogForUser(QStringLiteral("[Tun] The remembered Tun mode could not be restored: %1 (degraded: tun_unavailable).").arg(why));
        return why;
    }

    // ---- System proxy

    bool ConnectionManager::setSystemProxy(bool enable, const ModeChange &change) {
        ENGINE_CHECK_MAIN_THREAD();
        auto &settings = Settings();
        if (!m_options.systemProxy) {
            if (!enable) return false;
            LogForUser(QStringLiteral("System proxy is not available in headless mode; use Tun or point clients at the mixed inbound."));
            emit statusChanged();
            return false;
        }
        if (enable && settings.disable_mixed_inbound) { // nothing listens for it
            // Not from in here: it asks, and the caller is still busy with its own change.
            if (change.interactive) {
                QMetaObject::invokeMethod(this, [this] { m_policy->systemProxyNeedsMixedInbound(); }, Qt::QueuedConnection);
            }
            emit statusChanged();
            return false;
        }

        settings.spmode_system_proxy = enable;
        bool restarted = false;
        // With no profile it stays a wish until the next start.
        if (const auto running = m_state->running()) {
            m_systemProxy.apply(enable);
            // Some programs keep using the proxy over connections they already have.
            const bool closeConnections = !enable && settings.reset_proxy_on_disable_sp;
            if (closeConnections && change.restart) {
                restarted = m_runner->restart(running->id, change.interactive, change.restartSerial);
            }
        }
        if (change.save) {
            settings.remember_system_proxy = enable;
            settings.Save();
        }
        emit statusChanged();
        return restarted;
    }

    // ---- Tun

    bool ConnectionManager::setTun(bool enable, const ModeChange &change) {
        ENGINE_CHECK_MAIN_THREAD();
        auto &settings = Settings();
        const auto remember = [&] {
            if (!change.save) return;
            settings.remember_tun = enable;
            settings.Save();
        };
        // Tun is off already then, but would be tried again at the next launch.
        if (!enable && std::exchange(m_tunNotRestored, false)) {
            remember();
            emit statusChanged();
        }
        if (enable == settings.spmode_vpn) return false;
        if (enable && !canSwitchTunOn(change.interactive)) {
            emit statusChanged();
            return false;
        }

        m_tunNotRestored = false;
        m_tunAccess.forgetAnswer();
        remember();
        settings.spmode_vpn = enable;
        emit statusChanged();
        return restartForMode(change);
    }

    bool ConnectionManager::canSwitchTunOn(bool interactive) {
        // First: administrator rights would not help against another program's Tun.
        if (const auto reason = tunBlockedReason(); !reason.isEmpty()) {
            refuseTun(QStringLiteral("[Tun] Not enabling Tun: %1").arg(reason), reason, true);
            return false;
        }
        constexpr int answerMs = 1000;
        Core::RecheckTunDevice(answerMs);
        if (tunPrivileged() && TunAccess::WhyCoreCannot(true).isEmpty()) return true;
        return ensureTunPrivileges(interactive);
    }

    void ConnectionManager::refuseTun(const QString &logLine, const QString &reason, bool tell) {
        LogForUser(logLine);
        // Headless a notice is one more line in the same log.
        if (tell && !m_options.headless) PostNotice({NoticeLevel::Warning, EngineText::tr("Tun mode"), reason});
    }

    bool ConnectionManager::ensureTunPrivileges(bool interactive, bool confirmed) {
        if (Settings().disable_privilege_req) {
            LogForUser(EngineText::tr("User opted for no privilege req, some features may not work"));
            return true;
        }
        if (const auto reason = TunAccess::WhyCoreCannot(interactive); !reason.isEmpty()) {
            refuseTun(QStringLiteral("[Tun] The core cannot use Tun: %1").arg(reason), reason, interactive);
            return false;
        }
        return tunPrivileged() || (interactive && m_policy->requestCorePrivileges(confirmed));
    }

    bool ConnectionManager::tunPrivileged() {
        ENGINE_CHECK_MAIN_THREAD();
        return m_tunAccess.isPrivileged();
    }

    QString ConnectionManager::tunBlockedReason() {
        ENGINE_CHECK_MAIN_THREAD();
        if (Settings().spmode_vpn || m_state->runningTun()) return {};
        // A Tun that is coming up or going down now would be taken for somebody else's.
        const auto state = connectionState();
        if (state == ConnectionState::Connecting || state == ConnectionState::Stopping) return {};
        return m_tunAccess.heldByAnother(m_state->running() != nullptr);
    }

    // ---- Routing profile

    bool ConnectionManager::chooseRoute(int routeId, bool interactive, quint64 restartSerial) {
        ENGINE_CHECK_MAIN_THREAD();
        auto &settings = Settings();
        if (settings.current_route_id == routeId) return false;
        settings.current_route_id = routeId;
        settings.Save();
        if (m_state->resumeTarget() < 0) return false;

        const auto running = m_state->running();
        const int inUse = Session::RunningRouteId();
        if (running != nullptr && inUse >= 0 && Session::RouteOfGroup(running->gid) == inUse) {
            const auto group = Configs::dataManager->groupsRepo->GetGroup(running->gid);
            const auto name = group != nullptr ? group->name : QString::number(running->gid);
            LogForUser(EngineText::tr("The group \"%1\" uses its own routing profile, so the running profile keeps it.").arg(name));
            return false;
        }
        return restartForMode({.interactive = interactive, .restartSerial = restartSerial});
    }

    // Also a profile that is down only because its core is.
    bool ConnectionManager::restartForMode(const ModeChange &change) {
        return change.restart && m_runner->restart(m_state->resumeTarget(), change.interactive, change.restartSerial);
    }

    // ---- Kill switch

    void ConnectionManager::attachKillSwitch() {
        connect(Sys::KillSwitch::instance(), &Sys::KillSwitch::stateChanged, this, &ConnectionManager::onKillSwitchChanged);
        // As it is now, once the event loop runs and the front end can show it.
        QTimer::singleShot(0, this, &ConnectionManager::onKillSwitchChanged);
    }

    void ConnectionManager::onKillSwitchChanged() {
        using State = Sys::KillSwitch::State;
        const auto state = Sys::KillSwitch::instance()->state();
        const bool entered = std::exchange(m_killSwitchState, static_cast<int>(state)) != static_cast<int>(state);
        emit statusChanged();
        if (state != State::Failed) m_policy->killSwitchProblemResolved();
        else if (entered) m_policy->killSwitchProblem();
        if (entered && state == State::Armed) m_runner->killSwitchArmed();
    }

    void ConnectionManager::disableKillSwitch() {
        Settings().kill_switch = false;
        Settings().Save();
        Sys::KillSwitch::instance()->apply();
    }

    // ---- Restart to apply

    void ConnectionManager::noteRestartNeeded(RestartReason reason) {
        m_runner->noteRestartNeeded(reason);
    }

    void ConnectionManager::clearRestartNeeded() {
        m_runner->forgetRestartHints();
    }

    bool ConnectionManager::restartPending() const {
        return !m_runner->restartHints().isEmpty();
    }

    void ConnectionManager::applyPendingRestart() {
        // The start drops the hints that it covers.
        if (!m_runner->restart(m_state->resumeTarget(), true, 0)) clearRestartNeeded();
    }
}
