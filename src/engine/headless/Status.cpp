// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/Status.h"

#include "FenOsaVersion.h"
#include "include/api/RPC.h"
#include "include/base/App.h"
#include "include/base/Dialogs.h"
#include "include/base/Log.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/EngineHost.h"
#include "include/engine/app/ExitController.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/supervisor/CoreSupervisor.h"
#include "include/sys/KillSwitch.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <array>
#include <utility>

namespace Headless {
    namespace {
        using Engine::ConnectionState;
        using Engine::ConnectionManager;
        using Engine::CoreState;
        using Engine::CoreSupervisor;

        // Longer than this is stuck.
        constexpr qint64 patienceConnectingMs = 90'000;
        constexpr qint64 patienceStoppingMs = 45'000;

        constexpr std::array<const char *, Status::StepCount> stepNames{"api", "core", "kill_switch", "resume"};

        // The service manager and the log work line by line, and a profile may be called anything.
        QString asOneLine(QString text) {
            const auto breaksLine = [](QChar c) {
                const auto kind = c.category();
                return kind == QChar::Other_Control || kind == QChar::Separator_Line || kind == QChar::Separator_Paragraph;
            };
            std::replace_if(text.begin(), text.end(), breaksLine, u' ');
            return text;
        }

        QString statusNameOf(std::shared_ptr<Configs::Profile> profile, int otherwise) {
            if (profile == nullptr && otherwise >= 0) profile = Configs::dataManager->profilesRepo->GetProfile(otherwise);
            const int id = profile != nullptr ? profile->id : otherwise;
            if (profile == nullptr && id < 0) return QStringLiteral("profile");
            QString name;
            if (profile != nullptr) name = profile->outbound != nullptr ? profile->outbound->shownName() : profile->name;
            return name.isEmpty() ? QStringLiteral("profile %1").arg(id) : name;
        }

        // The fields that HEALTH has at any time.
        QJsonObject healthBasics(bool ok, bool ready, qint64 bootMs) {
            return {{QStringLiteral("ok"), ok},
                    {QStringLiteral("mode"), QStringLiteral("headless")},
                    {QStringLiteral("ready"), ready},
                    {QStringLiteral("pid"), QCoreApplication::applicationPid()},
                    {QStringLiteral("uptime_s"), (MonotonicMs() - bootMs) / 1000},
                    {QStringLiteral("headless_dialogs"), HeadlessDialogCount()}};
        }

        // A failure that no restart can repair is reported, but must not make a prober restart the program for ever.
        bool killSwitchFine() {
            const auto *killSwitch = Sys::KillSwitch::instance();
            return killSwitch->state() != Sys::KillSwitch::State::Failed || killSwitch->failedPersistently();
        }
    } // namespace

    Status::Status(Engine::EngineHost *engine, qint64 bootMs, QObject *parent) : QObject(parent), m_engine(engine), m_bootMs(bootMs) {
        const auto *connection = engine->connection();
        const auto *core = engine->supervisor();
        connect(connection, &ConnectionManager::connectionStateChanged, this, &Status::follow, Qt::DirectConnection);
        connect(connection, &ConnectionManager::statusChanged, this, &Status::refreshLine, Qt::DirectConnection);
        connect(core, &CoreSupervisor::stateChanged, this, [this] {
            // Every state of the core has a time limit of its own, so only one that never ends is a problem.
            m_coreUselessSince.reset();
            refreshLine();
        }, Qt::DirectConnection);
        connect(core, &CoreSupervisor::rpcConnected, this, &Status::refreshLine, Qt::DirectConnection);
        connect(core, &CoreSupervisor::coreStarted, this, [this] {
            // The engine has been told before us and has begun to connect the profile, or decided not to.
            done(Core);
            done(Resume);
        }, Qt::DirectConnection);
        connect(engine->exitController(), &Engine::ExitController::shutdownStarted, this, [this] {
            m_leaving = true;
            refreshLine();
        }, Qt::DirectConnection);
        connect(Sys::KillSwitch::instance(), &Sys::KillSwitch::stateChanged, this, &Status::refreshLine);
        m_line = line();
    }

    // ---- The start ----

    void Status::done(Step step) {
        if (m_done.test(step)) return;
        m_done.set(step);
        if (ready()) emit becameReady();
        refreshLine();
    }

    QStringList Status::missing() const {
        QStringList names;
        for (size_t step = 0; step < m_done.size(); ++step) {
            if (!m_done.test(step)) names << QLatin1String(stepNames[step]);
        }
        return names;
    }

    // ---- How long something takes ----

    void Status::follow(ConnectionState state) {
        m_state = state;
        m_stateSince = MonotonicMs();
        refreshLine();
    }

    qint64 Status::changingMs(ConnectionState state) const {
        return m_state == state ? qMax<qint64>(1, MonotonicMs() - m_stateSince) : 0;
    }

    qint64 Status::stuckSeconds() const {
        const auto tooLong = qMax(connectingMs() - patienceConnectingMs, stoppingMs() - patienceStoppingMs);
        return tooLong > 0 ? (tooLong + 999) / 1000 : 0;
    }

    bool Status::coreUseful() const {
        return m_engine->supervisor()->state() == CoreState::Connected && API::defaultClient != nullptr && API::defaultClient->IsConnected();
    }

    qint64 Status::coreUselessMs() {
        const auto state = m_engine->supervisor()->state();
        const bool final = state == CoreState::GaveUp || state == CoreState::ListenFailed || state == CoreState::ShuttingDown;
        if (final || coreUseful()) {
            m_coreUselessSince.reset();
            return 0;
        }
        const auto now = MonotonicMs();
        if (!m_coreUselessSince) m_coreUselessSince = now;
        return now - *m_coreUselessSince;
    }

    // ---- What others are told ----

    bool Status::healthy() const {
        return !m_leaving && ready() && coreUseful() && stuckSeconds() == 0 && killSwitchFine();
    }

    QString Status::line() const {
        if (m_leaving) return QStringLiteral("Stopping");
        if (!ready()) return QStringLiteral("Starting");
        return coreUseful() ? asOneLine(connectionLine()) : coreLine();
    }

    QString Status::coreLine() const {
        const auto *core = m_engine->supervisor();
        if (core->state() == CoreState::GaveUp) return QStringLiteral("Degraded: core_gave_up");
        const int failures = core->consecutiveFailures();
        if (failures <= 0) return QStringLiteral("Starting core");
        return QStringLiteral("Core restarting %1/%2").arg(failures).arg(CoreSupervisor::kGiveUpAfter);
    }

    QString Status::connectionLine() const {
        const int wanted = m_engine->connection()->lastProfileId();
        switch (m_engine->connectionState()) {
            case ConnectionState::Connecting:
                return QStringLiteral("Connecting ") + statusNameOf(nullptr, wanted);
            case ConnectionState::Stopping:
                return QStringLiteral("Stopping ") + statusNameOf(m_engine->runningSnapshot(), wanted);
            case ConnectionState::Running:
                return QStringLiteral("Connected ") + statusNameOf(m_engine->runningSnapshot(), wanted) +
                       (Configs::dataManager->settingsRepo->spmode_vpn ? QStringLiteral(" (Tun)") : QString());
            case ConnectionState::Idle:
                break;
        }
        const auto trouble = m_engine->degradedReason();
        return trouble.isEmpty() ? QStringLiteral("Idle") : QStringLiteral("Degraded: ") + trouble;
    }

    void Status::refreshLine() {
        const auto now = line();
        if (now == m_line) return;
        m_line = now;
        emit lineChanged(now);
    }

    QJsonObject Status::health() const {
        auto fields = healthBasics(healthy(), ready(), m_bootMs);
        fields.insert(QStringLiteral("stuck_s"), stuckSeconds());
        fields.insert(QStringLiteral("core_restarts"), m_engine->supervisor()->restartCount());
        fields.insert(QStringLiteral("previous_crash"), Logging::PreviousSessionCrashed());
        return fields;
    }

    QJsonObject Status::healthOfStart(qint64 bootMs) {
        auto fields = healthBasics(false, false, bootMs);
        fields.insert(QStringLiteral("state"), QStringLiteral("starting"));
        fields.insert(QStringLiteral("version"), QStringLiteral(FENOSA_VERSION));
        return fields;
    }
} // namespace Headless
