// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QObject>

#include "include/engine/EngineTypes.h"
#include "include/engine/FrontEnd.h"

namespace Engine {
    class ConnectionManager;
    class CoreSupervisor;

    // As the window ends the engine, unless changed.
    struct ShutdownOptions {
        int stopRpcTimeoutMs = 0; // 0: as long as any other request to the core
        bool stopTests = true;
        bool clearSystemProxy = true;
        int coreKillWaitMs = 30'000;
        bool persistModes = true; // the next start switches the system proxy and Tun as they are now

        // Whoever runs a program without a window expects it to end soon, and it has changed nothing outside of itself.
        static ShutdownOptions Headless() {
            return {.stopRpcTimeoutMs = 10'000, .stopTests = false, .clearSystemProxy = false, .coreKillWaitMs = 3000, .persistModes = false};
        }
    };

    // Ends the engine, in the one order that leaves the network and the settings as they should be. Main thread only.
    class ExitController final : public QObject {
        Q_OBJECT

    public:
        ExitController(PolicyRef policy, ConnectionManager *connection, CoreSupervisor *core, QObject *parent = nullptr);

        // Asks the front end to exit, but not at once: the caller first gets to send its answer or to close its window.
        // Unattended: there is nobody to answer a question, so only a plain exit or restart will do. False: nothing was asked,
        // because that is not possible or already happens.
        bool requestExit(ExitReason reason, bool unattended = true);

        // Stops everything and returns when it is done. The first call counts.
        void shutdown(bool interactive = true);

        // Remembers what the next start should bring back.
        void persistSessionState();

        // The window has begun to exit and may be waiting for administrator rights.
        bool exitInProgress() const { return m_exitInProgress; }
        void setExitInProgress(bool inProgress) { m_exitInProgress = inProgress; }

        void setShutdownOptions(const ShutdownOptions &options) { m_options = options; }

    signals:
        void shutdownStarted();
        void sessionPersisting(); // the last chance to put something into the settings
        void coreShutDown();      // the kill switch still works

    private:
        PolicyRef m_policy;
        ConnectionManager *m_connection;
        CoreSupervisor *m_core;
        bool m_exitInProgress = false;
        bool m_exitQueued = false;
        ShutdownOptions m_options;
    };
} // namespace Engine
