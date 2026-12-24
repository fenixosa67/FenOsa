// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/app/ExitController.h"

#include <QMetaObject>

#include <utility>

#include "include/api/remote/Server.hpp"
#include "include/base/Log.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EnginePolicy.h"
#include "include/engine/Lifecycle.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/connection/ConnectionManager.h"
#include "include/engine/supervisor/CoreSupervisor.h"
#include "include/sys/KillSwitch.hpp"

namespace Engine {
    namespace {
        constexpr int kWritesMs = 5000;

        Configs::SettingsRepo &values() { return *Configs::dataManager->settingsRepo; }
    } // namespace

    ExitController::ExitController(PolicyRef policy, ConnectionManager *connection, CoreSupervisor *core, QObject *parent)
        : QObject(parent), m_policy(std::move(policy)), m_connection(connection), m_core(core) {}

    bool ExitController::requestExit(ExitReason reason, bool unattended) {
        ENGINE_CHECK_MAIN_THREAD();
        const bool needsSomebody = reason != ExitReason::None && reason != ExitReason::Restart;
        if (unattended && needsSomebody) return false;
        if (m_exitQueued || m_exitInProgress || values().prepare_exit) return false;
        m_exitQueued = true;
        QMetaObject::invokeMethod(this, [this, reason, unattended] {
            m_policy->exitProgram(reason, unattended);
            // Refused, because the window waits for Windows to ask for administrator rights. The next request may do better.
            if (!values().prepare_exit) m_exitQueued = false;
        }, Qt::QueuedConnection);
        return true;
    }

    void ExitController::shutdown(bool interactive) {
        ENGINE_CHECK_MAIN_THREAD();
        // Some of the steps below run an event loop, from which another request to exit may come.
        if (values().prepare_exit) return;
        values().prepare_exit = true;
        emit shutdownStarted();
        LOG_INFO(QStringLiteral("prepare_exit started, tearing down proxy/tun/core"));

        // The same loops must not serve requests to an engine that is half gone.
        RemoteApi::Server::instance()->shutdown();
        // Even when it is off by now: the change may still be waiting to be made.
        if (m_options.clearSystemProxy) m_connection->applySystemProxy(false, true);
        emit sessionPersisting();
        persistSessionState();
        values().noSave = true; // what the steps below change is not the user's choice

        m_connection->stop({
            .block = true,
            .interactive = interactive,
            .rpcTimeoutMs = m_options.stopRpcTimeoutMs,
            .skipTests = !m_options.stopTests,
        });
        m_core->shutdown(m_options.coreKillWaitMs);
        emit coreShutDown();
        // As long as the core dies, it still has to hold back what would go around the tunnel.
        Sys::KillSwitch::instance()->shutdown();
        // The last results of tests and the traffic of the connection that has just ended.
        if (!Configs::dataManager->profilesRepo->WaitForWrites(kWritesMs)) {
            LOG_WARN(QStringLiteral("profile writes were still running at exit; the last test results may be lost"));
        }
    }

    void ExitController::persistSessionState() {
        ENGINE_CHECK_MAIN_THREAD();
        auto &settings = values();
        // Each of these is also saved as it changes, since a program does not always get to end in peace.
        if (const int id = Lifecycle::ResumeTargetId(); settings.remember_enable && id >= 0) settings.remember_id = id;
        if (m_options.persistModes) {
            settings.remember_system_proxy = settings.spmode_system_proxy;
            settings.remember_tun = settings.spmode_vpn;
        }
        settings.Save();
    }
} // namespace Engine
