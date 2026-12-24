// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/ServiceLink.h"

#include "include/base/Log.h"
#include "include/engine/app/ExitController.h"
#include "include/engine/headless/Status.h"
#include "include/sys/ServiceManager.hpp"

#include <QTimer>

#include <chrono>
#include <limits>
#include <utility>

namespace Headless {
    namespace {
        namespace Manager = Sys::ServiceManager;

        // While the start takes long: a minute more, asked for well before the last one is over.
        constexpr std::chrono::seconds moreTimeEvery{20};
        constexpr std::chrono::microseconds moreTime = std::chrono::seconds(60);
        // Three pings per watchdog period, but not more than one a second.
        constexpr int pingsPerPeriod = 3;
        constexpr qint64 shortestPingMs = 1000;
    } // namespace

    ServiceLink::ServiceLink(Status *status, const Engine::ExitController *exit, std::function<bool()> restarting, QObject *parent)
        : QObject(parent), m_status(status), m_restarting(std::move(restarting)) {
        connect(status, &Status::becameReady, this, &ServiceLink::onReady, Qt::DirectConnection);
        connect(status, &Status::lineChanged, this, &ServiceLink::onLine, Qt::DirectConnection);
        connect(exit, &Engine::ExitController::shutdownStarted, this, &ServiceLink::onLeaving, Qt::DirectConnection);
    }

    void ServiceLink::start() {
        if (m_watchdog == nullptr) feedWatchdog();
        if (m_moreTime == nullptr && m_phase == Phase::Starting && Manager::NotifyEnabled()) askForTime();
    }

    void ServiceLink::feedWatchdog() {
        const qint64 period = Manager::WatchdogUsec();
        if (period <= 0) return;
        const auto pingMs = qBound(shortestPingMs, period / (pingsPerPeriod * 1000), qint64(std::numeric_limits<int>::max()));
        m_watchdog = new QTimer(this);
        m_watchdog->setTimerType(Qt::PreciseTimer);
        connect(m_watchdog, &QTimer::timeout, this, [] { Manager::NotifyWatchdog(); });
        m_watchdog->start(int(pingMs));
        Manager::NotifyWatchdog();
        LOG_INFO(QStringLiteral("[systemd] Watchdog of %1 ms; pinging every %2 ms.").arg(period / 1000).arg(pingMs));
    }

    void ServiceLink::askForTime() {
        const auto ask = [] { Manager::NotifyExtendTimeout(moreTime.count()); };
        m_moreTime = new QTimer(this);
        connect(m_moreTime, &QTimer::timeout, this, ask);
        m_moreTime->start(moreTimeEvery);
        ask();
    }

    void ServiceLink::onReady() {
        if (m_phase != Phase::Starting) return;
        m_phase = Phase::Ready;
        if (m_moreTime != nullptr) m_moreTime->stop();
        m_told = m_status->line();
        Manager::NotifyReady(m_told);
        m_reloading = false;
    }

    void ServiceLink::onLine(const QString &line) {
        if (m_phase == Phase::Leaving || line == m_told) return;
        m_told = line;
        Manager::NotifyStatus(line);
    }

    void ServiceLink::onLeaving() {
        const auto before = std::exchange(m_phase, Phase::Leaving);
        if (before == Phase::Leaving) return;
        if (m_moreTime != nullptr) m_moreTime->stop();
        if (!m_restarting()) {
            Manager::NotifyStopping(QStringLiteral("Stopping"));
            return;
        }
        Manager::NotifyReloading(QStringLiteral("Restarting"));
        // systemd takes no notice of RELOADING while it still waits for the first READY.
        if (before == Phase::Ready) m_reloading = true;
    }

    // systemd up to 248 does not see the end of a process that is reloading until the time for the reload is over. READY ends the
    // reload. It needs a message of its own: of several states in one message only the last counts.
    void ServiceLink::giveUpReload() {
        if (!std::exchange(m_reloading, false)) return;
        Manager::NotifyReady(QStringLiteral("Stopping"));
        Manager::NotifyStopping(QStringLiteral("Stopping"));
    }
} // namespace Headless
