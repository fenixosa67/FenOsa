// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/connection/SystemProxySwitch.h"

#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/EngineText.h"
#include "include/net/LocalNetwork.h"
#include "include/sys/SystemProxy.hpp"

#include <QThread>

namespace Engine {
    namespace {
        QThread *worker() {
            static QThread *const thread = [] {
                auto *created = new QThread; // never deleted: the last change can come while the program ends
                created->start();
                return created;
            }();
            return thread;
        }

        void logProblem(const QString &error) {
            if (!error.isEmpty()) LogForUser(EngineText::tr("System proxy: %1").arg(error));
        }
    }

    void SystemProxySwitch::apply(bool enable, bool wait) {
        if (!enable) {
            m_setup->store(Setup::Off);
            runOnThread([] { logProblem(SystemProxy_Clear()); }, worker(), wait);
            return;
        }
        m_setup->store(Setup::Pending);
        // The address as it is now: settings changed later take effect with the next start.
        const auto &settings = Configs::Settings();
        const auto change = [setup = m_setup, host = LocalNetwork::InboundConnectHost(), port = settings.inbound_socks_port,
                             format = settings.proxy_scheme] {
            // Switched off again before its turn came: a starting profile asks for the proxy too.
            if (!Configs::Settings().spmode_system_proxy) return;
            const auto error = SystemProxy_Apply(host, port, format);
            setup->store(error.isEmpty() ? Setup::Applied : Setup::Failed);
            logProblem(error);
        };
        runOnThread(change, worker(), wait);
    }
}
