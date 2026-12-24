// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/BootResume.h"

#include "include/api/RPC.h"
#include "include/base/Log.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/Lifecycle.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/headless/BootHistory.h"
#include "include/engine/headless/ExitDesk.h"
#include "include/engine/supervisor/CoreSupervisor.h"

#include <QTimer>

#include <chrono>
#include <utility>

namespace Headless {
    namespace {
        using Engine::ConnectionManager;
        using Engine::ConnectionState;
        using Engine::CoreSupervisor;

        constexpr std::chrono::milliseconds steadyAfter{BootHistory::kSteadyMs};

        QString nameInBrackets(const Configs::Profile &profile) {
            const auto name = profile.outbound != nullptr ? profile.outbound->shownName() : profile.name;
            return name.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(name);
        }

        bool coreAnswers() {
            return API::defaultClient != nullptr && API::defaultClient->IsConnected();
        }
    } // namespace

    BootResume::BootResume(Engine::EngineHost *engine, BootHistory &history, const ExitDesk &exits, QObject *parent)
        : QObject(parent), m_engine(engine), m_history(history), m_exits(exits) {
        const auto *core = engine->supervisor();
        // Written down before the configuration is built: that can crash or hang as well.
        connect(engine->connection(), &ConnectionManager::startDispatching, this, [this](quint64 serial, int profile) {
            // Whatever is started now may be what brings the core down, so nothing is owed any more.
            m_owed = -1;
            if (m_start.serial != 0 && serial == m_start.serial) onDispatch(profile);
        }, Qt::DirectConnection);
        // For a start that did not get as far as that. The connection has been told before us.
        connect(core, &CoreSupervisor::coreStarted, this, [this](int profile) {
            if (profile == m_start.profileId) onDispatch(profile);
        }, Qt::DirectConnection);
        connect(core, &CoreSupervisor::coreExited, this, &BootResume::onCoreEnd, Qt::DirectConnection);
        connect(core, &CoreSupervisor::resumeCancelled, this, [this] { m_owed = -1; }, Qt::DirectConnection);
        connect(engine, &Engine::EngineControl::startFinished, this, &BootResume::onStartEnd, Qt::DirectConnection);
        connect(engine, &Engine::EngineControl::connectionStateChanged, this, [this](ConnectionState state) {
            ++m_changes;
            if (state == ConnectionState::Running) onRunning();
        }, Qt::DirectConnection);
    }

    // ---- Which profile ----

    int BootResume::remembered(bool wanted) const {
        if (!wanted) {
            LOG_INFO(QStringLiteral("[Resume] Off (--no-resume or FENOSA_RESUME); the core starts with no profile."));
            return -1;
        }
        const int last = Configs::dataManager->settingsRepo->remember_id;
        if (last < 0) {
            LOG_INFO(QStringLiteral("[Resume] No profile to resume."));
            return -1;
        }
        if (Configs::dataManager->profilesRepo->GetProfile(last) != nullptr) return last;
        LOG_INFO(QStringLiteral("[Resume] Profile %1 no longer exists; the core starts with no profile.").arg(last));
        return -1;
    }

    Engine::EngineHost::BootStart BootResume::choose(bool wanted) {
        const int last = remembered(wanted);
        if (last < 0) return {};
        const int profile = m_history.allowed(last);
        if (m_history.refused()) m_engine->setResumeSuppressed(true);
        if (profile < 0) return {};
        m_start = {.profileId = profile, .serial = m_engine->nextStartSerial()};
        m_phase = Phase::Waiting;
        LOG_INFO(QStringLiteral("[Resume] Resuming profile %1%2 once the core is up.")
                     .arg(QString::number(profile), nameInBrackets(*Configs::dataManager->profilesRepo->GetProfile(profile))));
        return m_start;
    }

    void BootResume::tryAgain() {
        if (m_owed < 0) return;
        // The restart of the core is only in the queue, so this is in place before the new core reports.
        if (!m_engine->supervisor()->setStartWhenUp(m_owed)) {
            LOG_WARN(QStringLiteral("[Core] No core process to resume profile %1 in; the stay-up retry no longer resumes it.").arg(m_owed));
            m_owed = -1;
            return;
        }
        m_engine->connection()->setBootStart({.profileId = m_owed, .interactive = false, .serial = m_start.serial});
        m_phase = Phase::Waiting;
    }

    // ---- What becomes of it ----

    void BootResume::onDispatch(int profile) {
        if (m_phase != Phase::Waiting) return;
        m_phase = Phase::Watched;
        m_history.watch(profile);
    }

    void BootResume::onCoreEnd() {
        ++m_changes;
        // After a crash the engine still wants the same profile. When the user has stopped it or taken another, it does not.
        const bool stillOurs = m_start.profileId >= 0 && Engine::Lifecycle::ResumeTargetId() == m_start.profileId;
        if (m_phase == Phase::Watched || stillOurs) {
            m_history.coreDied();
        } else {
            m_history.unwatch();
        }
    }

    void BootResume::onStartEnd(quint64 serial, int profile, Outcome outcome) {
        const bool started = outcome == Outcome::Started;
        if (started) {
            liftRefusal(profile);
            m_owed = -1;
        }
        // When the program is ending, its exit code decides who is to blame.
        if (m_exits.leaving() || m_start.serial == 0 || serial != m_start.serial) return;
        // The core gave up before the profile was tried, so it cannot be the cause.
        if (outcome == Outcome::CoreUnavailable && m_phase == Phase::Waiting) m_owed = profile;
        if (std::exchange(m_phase, Phase::Over) != Phase::Watched) return;
        if (started) {
            checkLater(profile);
        } else if (outcome == Outcome::CoreUnavailable && !coreAnswers()) {
            // The core died while it was starting the profile. That it has ended is mostly reported after this.
            m_history.coreDied();
        } else {
            m_history.unwatch();
        }
    }

    void BootResume::checkLater(int profile) {
        QTimer::singleShot(steadyAfter, this, [this, profile] {
            if (!m_history.watching()) return;
            const auto running = m_engine->runningSnapshot();
            if (running != nullptr && running->id == profile && m_engine->connectionState() == ConnectionState::Running) {
                isSteady(profile);
            } else {
                m_history.unwatch();
            }
        });
    }

    // Any profile that has run undisturbed for so long is fine, also one that the user has started.
    void BootResume::onRunning() {
        const auto running = m_engine->runningSnapshot();
        if (running == nullptr) return;
        QTimer::singleShot(steadyAfter, this, [this, profile = running->id, before = m_changes] {
            if (before == m_changes) isSteady(profile);
        });
    }

    void BootResume::isSteady(int profile) {
        const bool refused = m_history.refused();
        m_history.profileIsSteady(profile);
        m_history.otherProfileStarted(profile);
        if (refused && !m_history.refused()) m_engine->setResumeSuppressed(false);
    }

    void BootResume::liftRefusal(int profile) {
        if (!m_history.refused()) return;
        m_history.otherProfileStarted(profile);
        if (!m_history.refused()) m_engine->setResumeSuppressed(false);
    }
} // namespace Headless
