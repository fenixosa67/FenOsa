// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QObject>
#include <QString>

#include <functional>

class QTimer;

namespace Engine {
    class ExitController;
}

namespace Headless {
    class Status;

    // Tells the service manager (systemd, or whoever speaks its protocol) how the program is doing: READY, STATUS, STOPPING and
    // RELOADING, the watchdog, and requests for more time to start. Without a service manager nothing happens. Main thread.
    class ServiceLink final : public QObject {
    public:
        // restarting: asked at the beginning of the end; true when the program is going to replace itself in place.
        ServiceLink(Status *status, const Engine::ExitController *exit, std::function<bool()> restarting, QObject *parent = nullptr);

        // Just before the main loop. The watchdog is fed by a timer, whatever the state: that proves the loop is alive.
        void start();

        // We have said RELOADING, and no READY has followed yet.
        [[nodiscard]] bool reloading() const { return m_reloading; }
        // The process before us, whose place we have taken, has said it.
        void inheritReload() { m_reloading = true; }
        // Nobody will take our place after all.
        void giveUpReload();

    private:
        void feedWatchdog();
        void askForTime();
        void onReady();
        void onLine(const QString &line);
        void onLeaving();

        enum class Phase { Starting, Ready, Leaving };

        Status *m_status;
        std::function<bool()> m_restarting;
        Phase m_phase = Phase::Starting;
        bool m_reloading = false;
        QTimer *m_watchdog = nullptr;
        QTimer *m_moreTime = nullptr;
        QString m_told; // the last line that went out
    };
} // namespace Headless
