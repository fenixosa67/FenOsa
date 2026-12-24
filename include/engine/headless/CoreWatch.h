// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QObject>
#include <QString>

class QTimer;

namespace Engine {
    class EngineHost;
}

namespace Headless {
    class BootHistory;
    class BootResume;
    class ExitDesk;
    class Status;

    // What happens when the core cannot be got to work, or something hangs. As a rule the program ends, and the service manager
    // starts a new one. If that has not helped several times it stays, for the sake of its API, and tries the core now and then.
    // Main thread.
    class CoreWatch final : public QObject {
    public:
        CoreWatch(Engine::EngineHost *engine, Status *status, BootHistory &history, ExitDesk &exits, BootResume *resume, QObject *parent = nullptr);

        // For the log, at the start: the last runs never had a core that worked.
        static void announceStayingUp(int shakyBoots);

        // Just before the main loop: from now on nothing may take too long.
        void start();

    private:
        void onCoreConnected(bool connected);
        void onCoreSteady();
        void onGaveUp(const QString &reason);
        void retryCore();
        void look();
        void onTooLong(const QString &what, int exitCode);
        void stopWaitingForCore();
        [[nodiscard]] QString waitedForName(bool ofRunning) const;

        Engine::EngineHost *m_engine;
        Status *m_status;
        BootHistory &m_history;
        ExitDesk &m_exits;
        BootResume *m_resume;
        QTimer *m_steady; // runs while the core is connected, until that has lasted long enough
        QTimer *m_retry;
        QTimer *m_look = nullptr;
        bool m_acted = false; // against the present hang
    };
} // namespace Headless
