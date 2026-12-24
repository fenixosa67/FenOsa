// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EngineTypes.h"
#include "include/engine/FrontEnd.h"
#include "include/engine/RuntimeOptions.h"
#include "include/engine/connection/SystemProxySwitch.h"
#include "include/engine/connection/TunAccess.h"

#include <QList>
#include <QObject>
#include <QString>

#include <memory>

namespace Configs {
    class Profile;
}


namespace Engine {
    class AutoSelectorController;
    class CoreSupervisor;
    class ProfileRunner;
    class RunState;
    class StatsService;
    class TestRunner;
    class VpnAuthController;

    // The connection as the rest of the program sees it: the running profile, the Tun and system proxy modes, the routing
    // profile in use, and what the kill switch does to them. Lives on the main thread; other threads only where noted.
    class ConnectionManager final : public QObject {
        Q_OBJECT

    public:
        using ProxySetup = SystemProxySwitch::Setup;

        ConnectionManager(const PolicyRef &policy, CoreSupervisor *core, StatsService *stats, const RuntimeOptions &options,
                          QObject *parent = nullptr);
        // Before the event loop runs. All three have to outlive every start and stop.
        void attach(TestRunner *tests, AutoSelectorController *autoSelector, VpnAuthController *vpnAuth);
        // Once, before the first KillSwitch::apply(), or its first changes go unnoticed.
        void attachKillSwitch();

        // Ends in exactly one startFinished.
        void start(const StartRequest &request);
        // Before the core is started for the first time: its arrival starts this.
        void setBootStart(const StartRequest &request);
        // Any thread. block: returns when the profile is down, be it by this stop or by one under way; a start under way is
        // waited for first. Events are handled meanwhile. Stops after a crash and at the end of the program wait for no one.
        void stop(const StopOptions &options);
        quint64 nextStartSerial();

        ConnectionState connectionState() const;
        std::shared_ptr<Configs::Profile> runningSnapshot() const; // any thread
        bool runningTun() const;                                   // any thread; see RunState
        std::shared_ptr<RunState> state() const { return m_state; }
        // The profile of the last start, or of the last session.
        int lastProfileId() const;
        // The one to start when none is named; NoProfileId when there is none any more.
        int resolveLastProfile() const;

        // The modes. Each returns whether the profile is started again for the change.
        bool setSystemProxy(bool enable, const ModeChange &change = {});
        bool setTun(bool enable, const ModeChange &change = {});
        bool chooseRoute(int routeId, bool interactive = true, quint64 restartSerial = 0);

        // Any thread; see SystemProxySwitch.
        void applySystemProxy(bool enable, bool wait = false) { m_systemProxy.apply(enable, wait); }
        ProxySetup proxySetup() const { return m_systemProxy.setup(); }

        // The core has administrator rights; not known counts as no where it may not be waited for.
        bool tunPrivileged();
        // Asks the user for them when they are missing. confirmed: the user has agreed already.
        bool ensureTunPrivileges(bool interactive, bool confirmed = false);
        // Another program holds Tun, in words for the user. Empty also while Tun is on here.
        QString tunBlockedReason();
        // The Tun of the last session could not be switched on again.
        bool tunRestoreHeld() const { return m_tunNotRestored; }

        void disableKillSwitch();

        // «Restart to apply»: what the running profile does not have yet.
        void noteRestartNeeded(RestartReason reason);
        void clearRestartNeeded();
        bool restartPending() const;
        void applyPendingRestart();

    signals:
        // The types of these are not registered: direct connections only.
        void startFinished(quint64 serial, int profileId, Engine::StartOutcome outcome, const QString &error);
        // The start goes ahead: nothing stands in its way now. Comes again, with the same serial, for a start that had to wait.
        void startDispatching(quint64 serial, int profileId);
        void stopFinished(int profileId);
        void connectionStateChanged(Engine::ConnectionState state);

        // Something shown has changed. Not to be answered with a dialog, a start or a stop.
        void statusChanged();
        void busyChanged();
        void profileRowsChanged(const QList<int> &profileIds);
        void restartReasonsChanged();

    private:
        void onCoreStarted(int profileId);
        void onKillSwitchChanged();

        void restoreModes();
        // Headless: why the Tun of the last session is not on again.
        QString restoreTunHeadless();
        bool canSwitchTunOn(bool interactive);
        void refuseTun(const QString &logLine, const QString &reason, bool tell);
        bool restartForMode(const ModeChange &change);

        RuntimeOptions m_options;
        PolicyRef m_policy;
        std::shared_ptr<RunState> m_state;
        SystemProxySwitch m_systemProxy;
        TunAccess m_tunAccess;
        ProfileRunner *m_runner;
        bool m_tunNotRestored = false;
        int m_killSwitchState = -1; // as last seen; none yet
    };
}
