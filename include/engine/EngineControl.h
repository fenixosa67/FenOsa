// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EngineTypes.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>

namespace Configs {
    class Profile;
}

namespace Engine {
    struct ConnectionCloseResult;
    struct ConnectionSnapshot;

    // The engine as the API of the program and the smaller parts of the engine use it; EngineHost implements it. Main thread,
    // unless a function says otherwise.
    class EngineControl : public QObject {
        Q_OBJECT

    public:
        using QObject::QObject;

        // --- The connection ---

        virtual ConnectionState connectionState() const = 0;
        // The running profile as it was when it started; null when none runs. Any thread.
        virtual std::shared_ptr<Configs::Profile> runningSnapshot() const = 0;
        // Which profile a start without a name means.
        virtual int resolveLastProfile() = 0;

        // Every start, also one that has to wait or is overtaken, ends in one startFinished with its serial.
        virtual quint64 nextStartSerial() = 0;
        virtual void start(const StartRequest &request) = 0;
        virtual void stop(const StopOptions &options) = 0;

        // Changes that the running profile takes over only when it starts again.
        virtual void noteRestartNeeded(RestartReason reason) = 0; // ignored when no profile runs
        virtual bool restartPending() const = 0;

        // --- The modes. True: the running profile starts again because of the change ---

        virtual bool setSystemProxy(bool enable, const ModeChange &change) = 0;
        virtual bool setTun(bool enable, const ModeChange &change) = 0;
        virtual bool chooseRoute(int routeId, bool interactive, quint64 serial) = 0;

        virtual bool systemProxySupported() const = 0;
        // Whether the core has the rights for Tun. May have to ask the core and wait, see RuntimeOptions.
        virtual bool tunPrivileged() = 0;
        // Without a window: Tun was on in the last session and could not be switched on again.
        virtual bool tunRestoreHeld() const = 0;
        // Who else has a Tun device here that ours would disturb. Empty: nobody, or ours is up already.
        virtual QString tunBlockedReason() = 0;

        // --- Traffic and connections ---

        // Nothing if no profile runs, if traffic is not counted, or if the last count is older than that.
        virtual std::optional<LiveRates> freshLiveRates(qint64 maxAgeMs) const = 0;
        // Asks the core for its connections every second during the next ten, even if no window shows them.
        virtual void watchConnections() = 0;
        // What the core said last. Empty at first, and possibly left over from a profile that no longer runs.
        virtual ConnectionSnapshot connectionSnapshot() const = 0;
        // Does not wait: done comes later, on the main thread.
        virtual void closeConnections(const QStringList &ids, const std::function<void(const ConnectionCloseResult &)> &done) = 0;

        // --- Tests of servers ---

        virtual bool testsRunning() = 0;
        virtual bool testsStopRequested() const = 0; // any thread
        // False: not now, and nobody else is told. onFinished may come on a thread of the test.
        virtual bool runTests(TestKind kind, const QList<int> &profileIds, const std::function<void()> &onFinished) = 0;
        // Latency only, after the tests that run now.
        virtual void queueUrlTests(const QList<int> &profileIds, const std::function<void()> &onFinished) = 0;
        // NOT on the main thread, because it waits for the core's answer. The tests end some time after it.
        virtual void stopTests() = 0;
        // Forgets the results of one kind, or all. How many profiles had one.
        virtual int clearTestResults(const QList<int> &profileIds, std::optional<TestKind> kind = std::nullopt) = 0;

        // --- The program ---

        // None or Restart. The exit begins after this call and asks nothing. False: one has begun already.
        virtual bool requestExit(ExitReason reason) = 0;
        // After a restart the profile that runs now would run again.
        virtual bool resumesOnBoot() const = 0;
        // What is wrong with the program, in one of the words of the API. Empty: nothing.
        virtual QString degradedReason() const = 0;

    signals:
        void startFinished(quint64 serial, int profileId, Engine::StartOutcome outcome, const QString &error);
        void stopFinished(int profileId);
        void connectionStateChanged(Engine::ConnectionState state);
        // Something of these may look different now. On the main thread.
        void changed(Engine::ChangeTopics topics);
    };
}
