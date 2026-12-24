// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/CoreWatch.h"

#include "include/base/Log.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineHost.h"
#include "include/engine/app/ExitCodes.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/headless/BootHistory.h"
#include "include/engine/headless/BootResume.h"
#include "include/engine/headless/ExitDesk.h"
#include "include/engine/headless/Status.h"
#include "include/engine/supervisor/CoreSupervisor.h"

#include <QTimer>

#include <chrono>
#include <memory>
#include <utility>

namespace Headless {
    namespace {
        using Engine::CoreState;
        using Engine::CoreSupervisor;

        constexpr std::chrono::minutes retryEvery{5};
        constexpr std::chrono::seconds lookEvery{5};

        // The parts that do the work have time limits of their own. These are far beyond them.
        constexpr qint64 longestConnectingMs = 180'000;
        constexpr qint64 longestStoppingMs = 90'000;
        constexpr qint64 longestWithoutCoreMs = 60'000;
    } // namespace

    CoreWatch::CoreWatch(Engine::EngineHost *engine, Status *status, BootHistory &history, ExitDesk &exits, BootResume *resume, QObject *parent)
        : QObject(parent), m_engine(engine), m_status(status), m_history(history), m_exits(exits), m_resume(resume),
          m_steady(new QTimer(this)), m_retry(new QTimer(this)) {
        m_steady->setSingleShot(true);
        m_steady->setInterval(std::chrono::milliseconds(BootHistory::kSteadyMs));
        connect(m_steady, &QTimer::timeout, this, &CoreWatch::onCoreSteady);
        m_retry->setInterval(retryEvery);
        connect(m_retry, &QTimer::timeout, this, &CoreWatch::retryCore);

        const auto *core = engine->supervisor();
        connect(core, &CoreSupervisor::coreGaveUp, this, &CoreWatch::onGaveUp);
        connect(core, &CoreSupervisor::stateChanged, this, [this](CoreState state) { onCoreConnected(state == CoreState::Connected); },
                Qt::DirectConnection);
        connect(core, &CoreSupervisor::listenFailed, this, [](const QString &error) {
            LOG_ERROR(QStringLiteral("The core IPC listener failed: %1").arg(error));
        });
    }

    void CoreWatch::announceStayingUp(int shakyBoots) {
        LOG_WARN(QStringLiteral("[Core] The last %1 boots never had a core connected for %2 s, so this one does not exit %3 when "
                                "the core gives up: it stays up (degraded core_gave_up) for the API and retries the core every %4 min.")
                     .arg(shakyBoots)
                     .arg(BootHistory::kSteadyMs / 1000)
                     .arg(Engine::ExitCode::CoreGaveUp)
                     .arg(retryEvery.count()));
    }

    void CoreWatch::start() {
        if (m_look != nullptr) return;
        m_look = new QTimer(this);
        connect(m_look, &QTimer::timeout, this, &CoreWatch::look);
        m_look->start(lookEvery);
    }

    // ---- A core that works ----

    void CoreWatch::onCoreConnected(bool connected) {
        if (connected) {
            m_steady->start();
        } else {
            m_steady->stop();
        }
    }

    void CoreWatch::onCoreSteady() {
        if (m_exits.settled() || m_engine->supervisor()->state() != CoreState::Connected) return;
        const bool stayedUp = m_history.staysUp();
        m_history.coreIsSteady();
        if (!stayedUp) return;
        m_retry->stop();
        LOG_INFO(QStringLiteral("[Core] The core stayed connected for %1 s; a core give-up exits %2 again.")
                     .arg(BootHistory::kSteadyMs / 1000)
                     .arg(Engine::ExitCode::CoreGaveUp));
    }

    // ---- A core that does not ----

    void CoreWatch::onGaveUp(const QString &reason) {
        if (!m_history.staysUp()) return m_exits.request(Engine::ExitCode::CoreGaveUp, QStringLiteral("the core gave up: ") + reason);
        if (m_exits.leaving()) return;
        LOG_ERROR(QStringLiteral("[Core] %1; staying up so the API stays reachable (the last %2 boots never got a working core); "
                                 "retrying the core every %3 min")
                      .arg(reason, QString::number(m_history.shakyBoots()), QString::number(retryEvery.count())));
        stopWaitingForCore();
        m_retry->start();
    }

    void CoreWatch::retryCore() {
        auto *core = m_engine->supervisor();
        if (core->state() != CoreState::GaveUp || m_exits.leaving()) return;
        LOG_INFO(QStringLiteral("[Core] Starting the core again (retried every %1 min while it gives up).").arg(retryEvery.count()));
        if (core->resetCore()) m_resume->tryAgain();
    }

    // The start is as complete as it will get. The status line tells what is wrong.
    void CoreWatch::stopWaitingForCore() {
        m_status->done(Status::Core);
        m_status->done(Status::Resume);
    }

    // ---- Something hangs ----

    void CoreWatch::look() {
        if (m_exits.leaving()) return;
        // Asked every time, because the first question starts the clock.
        const auto withoutCore = m_status->coreUselessMs();
        const auto connecting = m_status->connectingMs();
        const auto stopping = m_status->stoppingMs();
        if (connecting > longestConnectingMs) {
            onTooLong(QStringLiteral("connecting to %1 for %2 s").arg(waitedForName(false)).arg(connecting / 1000), Engine::ExitCode::Stuck);
        } else if (stopping > longestStoppingMs) {
            onTooLong(QStringLiteral("stopping %1 for %2 s").arg(waitedForName(true)).arg(stopping / 1000), Engine::ExitCode::Stuck);
        } else if (withoutCore > longestWithoutCoreMs) {
            onTooLong(QStringLiteral("the core has not been usable for %1 s").arg(withoutCore / 1000), Engine::ExitCode::CoreGaveUp);
        } else {
            m_acted = false;
        }
    }

    void CoreWatch::onTooLong(const QString &what, int exitCode) {
        if (!m_history.staysUp()) return m_exits.request(exitCode, what);
        if (std::exchange(m_acted, true)) return;
        LOG_ERROR(QStringLiteral("[Watchdog] %1; staying up (stay-up mode), resetting the core").arg(what));
        stopWaitingForCore();
        m_engine->supervisor()->resetCore();
    }

    QString CoreWatch::waitedForName(bool ofRunning) const {
        const int last = m_engine->connection()->lastProfileId();
        auto profile = ofRunning ? m_engine->runningSnapshot() : nullptr;
        if (profile == nullptr && last >= 0) profile = Configs::dataManager->profilesRepo->GetProfile(last);
        const int id = profile != nullptr ? profile->id : last;
        if (id < 0) return QStringLiteral("a profile");
        QString name;
        if (profile != nullptr) name = (profile->outbound != nullptr ? profile->outbound->shownName() : profile->name).simplified();
        return name.isEmpty() ? QStringLiteral("profile %1").arg(id) : name;
    }
} // namespace Headless
