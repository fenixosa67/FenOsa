// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <memory>
#include <optional>

#include <QJsonObject>
#include <QList>
#include <QStringList>

#include "include/engine/EngineControl.h"
#include "include/engine/FrontEnd.h"
#include "include/engine/RuntimeOptions.h"

namespace RemoteApi {
    class Router;
}

namespace Fenosa::Schedule {
    class JobScheduler;
}

namespace Engine {
    class AutoSelectorController;
    class ConnectionManager;
    class CoreSupervisor;
    class ExitController;
    class StatsService;
    class TestRunner;
    class VpnAuthController;

    // The engine: everything that works without a window. Builds its parts, connects them, and is what the API of the program
    // drives. There is one, and it stays until the process ends. Main thread only, unless said otherwise.
    class EngineHost final : public EngineControl {
        Q_OBJECT

    public:
        // Builds everything and starts nothing. Needs the settings, the translation, the log and API::defaultClient.
        static EngineHost *create(const RuntimeOptions &options = {});

        // What to connect to as soon as the core runs; no profile means nothing.
        struct BootStart {
            int profileId = -1;
            quint64 serial = 0;
        };

        // Starts the core and what belongs to it, now that somebody is there to be asked. Without bootStart the profile used
        // last is connected again, if the user wants that. The observer may be null.
        void init(EnginePolicy *policy, TestObserver *observer, std::optional<BootStart> bootStart = std::nullopt);

        // From here on the engine decides for itself: the window goes away.
        void detachFrontEnd();

        // Returns when everything is stopped. Not interactive: trouble on the way is only logged.
        void shutdown(bool interactive = true);

        // Puts settings into effect after they have been saved. The effects are bits of SettingsSchema, the keys their names in
        // the database. Only when interactive may this ask the user something.
        void applySettingsEffects(const QStringList &changedKeys, quint32 effects, bool interactive);

        // A run without a window has not connected on its own, because it had crashed too often. Shown until cleared.
        void setResumeSuppressed(bool suppressed) { m_resumeSuppressed = suppressed; }

        // The status as the API gives it.
        QJsonObject statusJson() const;

        const RuntimeOptions &options() const { return m_options; }
        PolicyRef policy() const { return m_policy; }
        ConnectionManager *connection() const { return m_connection; }
        CoreSupervisor *supervisor() const { return m_core; }
        StatsService *stats() const { return m_stats; }
        TestRunner *tests() const { return m_tests; }
        AutoSelectorController *autoSelector() const { return m_autoSelector; }
        VpnAuthController *vpnAuth() const { return m_vpnAuth; }
        ExitController *exitController() const { return m_exit; }

        // The configuration that runs has a Tun device. Any thread.
        bool runningTun() const;

        ConnectionState connectionState() const override;
        std::shared_ptr<Configs::Profile> runningSnapshot() const override;
        int resolveLastProfile() override;
        quint64 nextStartSerial() override;
        void start(const StartRequest &request) override;
        void stop(const StopOptions &options) override;
        bool setSystemProxy(bool enable, const ModeChange &change) override;
        bool setTun(bool enable, const ModeChange &change) override;
        bool chooseRoute(int routeId, bool interactive, quint64 serial) override;
        void noteRestartNeeded(RestartReason reason) override;
        bool restartPending() const override;
        bool tunPrivileged() override;
        bool tunRestoreHeld() const override;
        QString tunBlockedReason() override;

        std::optional<LiveRates> freshLiveRates(qint64 maxAgeMs) const override;
        void watchConnections() override;
        ConnectionSnapshot connectionSnapshot() const override;
        void closeConnections(const QStringList &ids, const std::function<void(const ConnectionCloseResult &)> &done) override;

        bool testsRunning() override;
        bool testsStopRequested() const override;
        bool runTests(TestKind kind, const QList<int> &profileIds, const std::function<void()> &onFinished) override;
        void queueUrlTests(const QList<int> &profileIds, const std::function<void()> &onFinished) override;
        void stopTests() override;
        int clearTestResults(const QList<int> &profileIds, std::optional<TestKind> kind = std::nullopt) override;

        bool requestExit(ExitReason reason) override;
        QString degradedReason() const override;
        bool systemProxySupported() const override;
        bool resumesOnBoot() const override;

    signals:
        // Settings that the window shows have changed.
        void statusChanged();

        // The results of some profiles of these groups are gone.
        void testResultsCleared(const QList<int> &groupIds);

    private:
        explicit EngineHost(const RuntimeOptions &options);
        ~EngineHost() override = default;

        void connectParts();
        void followSubscriptions();
        void announceChanges();
        void planJobs();
        void answerApi();

        RuntimeOptions m_options;
        PolicyRef m_policy;
        ObserverRef m_observer;
        StatsService *m_stats;
        CoreSupervisor *m_core;
        ConnectionManager *m_connection;
        VpnAuthController *m_vpnAuth;
        TestRunner *m_tests;
        AutoSelectorController *m_autoSelector;
        ExitController *m_exit;
        Fenosa::Schedule::JobScheduler *m_jobs;
        RemoteApi::Router *m_router;
        bool m_initialized = false;
        bool m_ready = false; // the API may change something
        bool m_resumeSuppressed = false;
    };

    // Null before EngineHost::create().
    EngineHost *host();
} // namespace Engine
