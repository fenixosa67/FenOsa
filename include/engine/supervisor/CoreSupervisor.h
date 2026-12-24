// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/Choices.h"
#include "include/engine/supervisor/RestartPolicy.h"

#include <QElapsedTimer>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QTimer>

#include <atomic>
#include <functional>

class QLocalServer;
class QLocalSocket;

namespace API {
    struct PrivilegeInfo;
}

namespace Engine {
    class CoreProcess;

    enum class CoreState { NotStarted, Starting, Connected, Backoff, GaveUp, ListenFailed, ShuttingDown };

    // Keeps the core running: starts it, lets it connect back, starts it again when it goes down, and gives up when that does
    // not help. Lives on the main thread, and so do its signals and methods unless noted. The process itself and what it
    // prints belong to the DS_cores thread, on which a stop of the running profile may block.
    class CoreSupervisor final : public QObject {
        Q_OBJECT

    public:
        static constexpr int kGiveUpAfter = RestartPolicy::giveUpAfter;

        explicit CoreSupervisor(QObject *parent = nullptr);
        ~CoreSupervisor() override;

        // Opens the channel on which the core connects. Without it there will be no core; the user is told.
        bool listen();
        // After listen() and the first KillSwitch::apply(). The profile starts with the core; below 0 none does.
        void start(int profileId);
        // For good. Returns when the core is gone; events are handled meanwhile.
        void shutdown(int killWaitMs = 30000);
        // During a shutdown that takes too long for the user: kills the core and does not wait. A stop that it was asked for
        // fails at once then.
        void killForExit();

        // Restarts that were asked for. They do not count as failures, and also bring back a core that was given up on.
        // Whether there will be a core.
        bool resetCore();                       // the user's «Restart core»: nothing runs afterwards
        bool restartNotListening(int profileId); // it does not answer; the profile starts with the next one
        void restartForGuard();                 // what setStartWhenUp() named starts with the next one
        void killForPrivilegeChange();          // any thread, waits; what runs now runs again afterwards

        // The profile that the core brings up on its arrival. Each replaces the one before and returns whether it can still
        // come to that: there is a core at all, or, for the second, one on its way.
        bool setStartWhenUp(int profileId);
        bool deferToStartingCore(int profileId);
        int startWhenUp() const { return m_startWhenUp; }
        // The user's stop: nothing comes back with the core.
        void cancelResume();
        // The core has connected, but coreStarted is still to come: it is being asked for its rights.
        bool awaitingCoreStarted() const { return m_asksForRights; }

        CoreState state() const { return m_state; } // any thread
        bool canStartCore() const;                  // any thread; not without a channel, nor at the end of the program
        // Why there is no core, for the user; empty when there is one or will be.
        QString lastFailure() const { return m_lastFailure; }
        // Any thread. On Windows the core with administrator rights, once known, not the one that started it.
        qint64 corePid() const;
        int restartCount() const { return m_restarts; }
        int consecutiveFailures() const { return m_policy.failures(); }
        // Any thread. The core runs, but as one the kill switch does not let through. Never on Windows, where it goes by the
        // program file.
        bool runningWithoutGuardIdentity() const;

    signals:
        // There is a connection; comes before coreStarted.
        void rpcConnected();
        // The core is ready. The profile is to be started now; below 0 none is.
        void coreStarted(int profileId);
        // It keeps going down and is left alone until a restart is asked for.
        void coreGaveUp(const QString &reason);
        void listenFailed(const QString &error);
        // Direct connections only: the type is not registered.
        void stateChanged(Engine::CoreState state);
        // It went down by itself.
        void coreExited(bool wasConnected);
        // By cancelResume().
        void resumeCancelled();

    private:
        // One launch of the core, by the number that CoreProcess gives it. What is reported about it comes from other threads
        // and may arrive when the next one is already there.
        struct Launch {
            quint64 number = 0;
            bool isOver = false; // it has exited, or a restart is on the way to it
            bool hasConnected = false;
            bool isTooLate = false; // did not connect in time, and is being killed
            QElapsedTimer connected;
        };
        struct Exit {
            bool neverRan = false;
            int code = -1; // -1: crashed, or never ran
            QString lastWords;
        };

        // nullptr for a launch that is over.
        Launch *launchOf(quint64 number);
        quint64 currentLaunch() const;

        // DS_cores.
        void follow(CoreProcess *process);
        void onProcessGone(CoreProcess *process, bool wasRunning, const std::function<QString(quint64)> &lastWords);
        void tellExit(quint64 number, const Exit &exit);

        void onSpawned(quint64 number);
        void onNewConnection();
        void onConnectTimeout();
        // Retries only make up for an answer that did not come: coreStarted has been sent then.
        void askForRights(quint64 number, int retry);
        void onRights(quint64 number, int retry, bool answered, const API::PrivilegeInfo &rights);
        void noteRights(quint64 number, const API::PrivilegeInfo &rights);

        void onExit(quint64 number, const Exit &exit);
        void noteCause(const Launch &launch, const Exit &exit);
        bool dropsGuardIdentity(const Exit &exit, bool served);
        void chooseNextProfile();
        void giveUp(const QString &cause);

        void respawnIn(int delayMs);
        void respawnNow(const std::function<void()> &before = {}); // before: DS_cores
        void forgetFailures();
        void killAndRespawn(const std::function<void()> &before, bool wait);
        void stopRestarting();
        bool isEnding() const;
        void setState(CoreState state);

        QString m_program;
        bool m_debug = false;
        QLocalServer *m_server = nullptr;
        // Guards the pointer: the process is created on DS_cores, and never deleted.
        mutable QMutex m_processMutex;
        CoreProcess *m_process = nullptr;

        std::atomic<CoreState> m_state{CoreState::NotStarted};
        // The launch that is killed on purpose. Set on DS_cores right before that.
        std::atomic<quint64> m_killedLaunch{0};

        Launch m_launch;
        RestartPolicy m_policy;
        QTimer m_respawnTimer;
        QTimer m_connectTimer;
        int m_startWhenUp = Configs::NoProfileId;
        bool m_asksForRights = false;
        int m_restarts = 0;
        QString m_lastFailure;
        QString m_lastCoreError;
    };
}
