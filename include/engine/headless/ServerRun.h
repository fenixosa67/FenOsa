// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Overlay.hpp"
#include "include/engine/headless/ApiListener.h"
#include "include/engine/headless/CommandLine.h"
#include "include/engine/headless/RestartMode.h"
#include "include/engine/headless/StartAgain.h"
#include "include/engine/headless/UnixSignals.h"
#include "include/startup/DataFolder.h"

#include <QString>

#include <memory>
#include <optional>

namespace Engine {
    class EngineHost;
}

namespace Fenosa {
    class FolderLock;
    class InstanceChannel;
}

namespace Headless {
    class Predecessor;
    class Runtime;

    // The program at work: from the claim on the data folder to the exit code. One object, used once. Main thread.
    class ServerRun {
    public:
        struct Plan {
            Options options;
            RemoteApi::Overlay api;
            Fenosa::DataFolder folder;
            QString folderSource;
            RestartChoice restart;
            qint64 bootMs = 0; // when the process began, see MonotonicMs()
        };

        // The lock has to outlive the QCoreApplication, so it belongs to the caller.
        ServerRun(Plan plan, Invocation invocation, Predecessor &predecessor, Fenosa::FolderLock &lock);
        // Cleans up after a start that has failed half way.
        ~ServerRun();
        Q_DISABLE_COPY_MOVE(ServerRun)

        int run();

    private:
        // The steps of the start. False: the program ends with m_exitCode, and has said why.
        bool claimFolder();
        bool openChannel();
        bool catchStops();
        bool openFolder();
        bool startListener();
        bool startEngine();
        // Only the console hears about it, or also the log.
        bool refuse(const QString &why, int exitCode);
        bool giveUp(const QString &why, int exitCode);

        void beginLog();
        [[nodiscard]] QString firstLine() const;
        void prepareEngine();
        void enterLoop();
        void handleStops();
        int leaveLoop(int loopResult);
        int restart();

        Plan m_plan;
        Invocation m_invocation;
        Predecessor &m_predecessor;
        Fenosa::FolderLock &m_lock;
        int m_exitCode = 0;
        bool m_started = false; // the main loop has taken over; from then on the exit desk looks after the end
        bool m_apiComesLater = false;

        // The runtime goes first: it uses the others.
        std::unique_ptr<Fenosa::InstanceChannel> m_channel;
#ifdef Q_OS_UNIX
        std::optional<UnixSignals> m_signals;
#endif
        ApiListener m_listener;
        Engine::EngineHost *m_engine = nullptr; // once it has been started
        std::unique_ptr<Runtime> m_runtime;
    };
} // namespace Headless
