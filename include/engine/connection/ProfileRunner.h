// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/Choices.h"
#include "include/engine/EngineTypes.h"
#include "include/engine/FrontEnd.h"
#include "include/engine/RuntimeOptions.h"
#include "include/engine/connection/CoreRun.h"
#include "include/engine/connection/RestartHints.h"

#include <QDeadlineTimer>
#include <QList>
#include <QObject>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

namespace Engine {
    class AutoSelectorController;
    class CoreSupervisor;
    class RunState;
    class StatsService;
    class TestRunner;
    class VpnAuthController;

    // Decides which profile comes up and goes down, and when. One start and one stop at a time: a second start is refused, a
    // stop waits for the start under way, a start that needs the core or the kill switch first is parked until those are ready.
    // Main thread, as are its signals, unless noted. Part of ConnectionManager.
    class ProfileRunner final : public QObject {
        Q_OBJECT

    public:
        ProfileRunner(std::shared_ptr<RunState> state, const PolicyRef &policy, CoreSupervisor *core, StatsService *stats,
                      const RuntimeOptions &options, std::function<void(bool enable)> applySystemProxy, QObject *parent);
        void attach(TestRunner *tests, AutoSelectorController *autoSelector, VpnAuthController *vpnAuth);

        // Ends in exactly one startFinished.
        void start(const StartRequest &request);
        // Whether there was a profile to start again.
        bool restart(int profileId, bool interactive, quint64 serial);
        // Any thread but the one of the ordered work. For options.block see ConnectionManager.
        void stop(const StopOptions &options);

        ConnectionState connectionState() const;
        int lastTarget() const { return m_lastTarget; }
        void setLastTarget(int profileId) { m_lastTarget = profileId; }
        quint64 nextSerial() { return ++m_lastSerial; }

        // The core: the request that its first arrival is to start, that it has arrived, what it brings to start, and that it
        // will not come any more. whyNoTun is why Tun could not be switched on again; empty when nothing is wrong with it.
        void startWithCore(const StartRequest &request);
        void coreArrived() { m_guardRestart = {}; }
        void startAfterCore(int profileId, const QString &whyNoTun);
        void coreGaveUp(const QString &reason);
        void killSwitchArmed();

        // Only noted while there is something that a restart would change.
        void noteRestartNeeded(RestartReason reason);
        void forgetRestartHints();
        const RestartHints &restartHints() const { return m_hints; }

    signals:
        void startFinished(quint64 serial, int profileId, Engine::StartOutcome outcome, const QString &error);
        void startDispatching(quint64 serial, int profileId);
        void stopFinished(int profileId);
        void connectionStateChanged(Engine::ConnectionState state);
        void statusChanged();
        void busyChanged();
        void profileRowsChanged(const QList<int> &profileIds);
        void restartReasonsChanged();

    private:
        using Callbacks = QList<std::function<void()>>;

        struct Start {
            StartRequest request;
            std::shared_ptr<Configs::Profile> profile;
            std::shared_ptr<Configs::BuildConfigResult> config;
            quint64 intent = 0;
            RestartHints::Moment builtAt = 0; // hints noted later are not in the configuration
        };

        // A stop that waits for the start under way; later ones are merged into it.
        struct HeldStop {
            StopOptions options;
            Callbacks done;
            bool byUser = false; // then the start does not go to the core any more
        };

        enum class CoreIs { AboutToTell, Deaf, Starting, NotLetThrough, YetToBeStarted };

        // A start, step by step.
        bool killSwitchLets(const StartRequest &request, const std::shared_ptr<Configs::Profile> &profile);
        QString whyBusy() const;
        void build(Start start);
        void launch(const Start &start);
        void takeOver(const Start &start);
        void finishStart(const Start &start, const CoreRun::Launched &launched);
        void tellWhyNotStarted(const Start &start, const CoreRun::Launched &launched);
        void endStart();
        void startAgainWithGeoFiles(int profileId, quint64 intent);

        void report(const StartRequest &request, StartOutcome outcome, const QString &error = {});
        // Reports it and tells the user, in the log when nobody is there.
        void refuse(const StartRequest &request, StartOutcome outcome, const QString &title, const QString &error);
        void refuseAsBusy(const StartRequest &request, const QString &why);

        // Parked starts. The one that was there before is reported as superseded.
        void park(std::optional<StartRequest> &place, const std::optional<StartRequest> &request);
        void leaveToCore(const StartRequest &request, CoreIs core);
        bool wakeCore(int profileId, CoreIs core);
        void callOffStarts();

        // done runs when nothing is up any more.
        void decideStop(const StopOptions &options, const Callbacks &done);
        void holdStop(const StopOptions &options, const Callbacks &done, bool byUser);
        // switching: a start's own stop of the profile before it.
        void beginStop(const StopOptions &options, bool switching, const Callbacks &done);
        bool takeDown(const StopOptions &options, const std::function<void()> &answered);
        void finishStop(int profileId, bool manual, bool switching);

        void publishState();

        std::shared_ptr<RunState> m_state;
        PolicyRef m_policy;
        CoreSupervisor *m_core;
        StatsService *m_stats;
        TestRunner *m_tests = nullptr;
        AutoSelectorController *m_autoSelector = nullptr;
        VpnAuthController *m_vpnAuth = nullptr;
        RuntimeOptions m_options;
        std::function<void(bool enable)> m_applySystemProxy; // any thread

        // Counts the wishes: every start and every stop by the user. What was put off compares it to see whether it is still
        // wanted. Any thread.
        std::atomic<quint64> m_intent{0};
        quint64 m_lastSerial = 0;
        int m_lastTarget = Configs::NoProfileId;

        bool m_starting = false; // from before the build until the end of finishStart()
        bool m_stopping = false;
        ConnectionState m_published = ConnectionState::Idle;
        std::optional<HeldStop> m_held;
        Callbacks m_stopWaiters;

        std::optional<StartRequest> m_waitsForKillSwitch;
        bool m_askedKillSwitch = false;
        // The core only hands back a profile id, so the rest of the request is kept here.
        std::optional<StartRequest> m_waitsForCore;
        quint64 m_launchSerial = 0; // of the start that came with the launch of the program, until the core arrives
        QDeadlineTimer m_guardRestart; // runs while the core is restarted for the kill switch

        RestartHints m_hints;
        int m_geoRetried = Configs::NoProfileId;
    };
}
