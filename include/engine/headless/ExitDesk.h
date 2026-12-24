// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QObject>
#include <QString>

#include <optional>

namespace Headless {
    class BootHistory;

    // The one place where it is decided that the process ends, why, and with which exit code. The first request counts; only a
    // stop may still take the place of a restart. Main thread, except for request().
    class ExitDesk final : public QObject {
    public:
        explicit ExitDesk(BootHistory &history, QObject *parent = nullptr);

        // Any thread. Carried out from the main loop, as soon as that runs.
        void request(int code, const QString &reason);
        // SIGTERM, Ctrl+C, the service manager. The second one does not wait for the core to end by itself.
        void stop(const QString &source);
        // Straight to the second one, if this is the first.
        void stopFast(const QString &source);

        // Call it from inside exec(): an exit() before that is lost.
        void loopRuns();
        [[nodiscard]] bool isLoopRunning() const { return m_loopRuns; }

        // The computer is going down: writes down the exit now, and leaves the rest to the caller.
        void leaveAtOnce(const QString &reason);

        // An exit has been asked for, here or by the engine.
        [[nodiscard]] bool leaving() const;
        // It is written down, and the engine is being taken down.
        [[nodiscard]] bool settled() const { return m_settled; }
        [[nodiscard]] bool restarting() const;
        // The exit code of the process when the main loop has returned this one.
        [[nodiscard]] int codeOr(int loopResult) const { return m_code.value_or(loopResult); }

        // The restart in place did not work, and the process ends instead. For the next run to read.
        void noteFailedRestart(const QString &why);

    private:
        void carryOutLater();
        void carryOut();
        void settle();
        void stopInsteadOfRestart(const QString &reason);
        void killCore(const QString &source);

        BootHistory &m_history;
        std::optional<int> m_code;
        QString m_reason;
        bool m_loopRuns = false;
        bool m_queued = false;
        bool m_settled = false;
        bool m_stopWaits = false; // a second stop, held until the engine is being taken down
        bool m_coreKilled = false;
    };
} // namespace Headless
