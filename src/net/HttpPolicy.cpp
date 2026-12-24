// FenOsa · 2026-12-23 · GPL-3.0
#include "include/net/Http.h"

#include "include/base/App.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/Lifecycle.h"
#include "include/net/LocalNetwork.h"
#include "include/sys/KillSwitch.hpp"

namespace Http {
    Policy CurrentPolicy() {
        const auto &settings = *Configs::dataManager->settingsRepo;
        return {settings.GetUserAgent(), !settings.net_insecure, dataFolder};
    }

    Route RouteFor(bool useProxy, bool subscriptionDownload) {
        const auto &settings = *Configs::dataManager->settingsRepo;
        const bool running = Engine::Lifecycle::RunningProfileId() >= 0;
        const bool guarded = Sys::KillSwitch::BlocksAppTraffic();
        // The system proxy mode alone is a preference: the very first subscription has to be downloaded before anything can run.
        const bool preferred = settings.spmode_system_proxy && (running || !subscriptionDownload);
        if (!useProxy && !guarded && !settings.net_use_proxy && !preferred) return {};

        if (!running) {
            return {{}, guarded ? QObject::tr("The kill switch blocks this request while no profile is running.")
                                : QObject::tr("Request with proxy but no profile started.")};
        }
        if (settings.disable_mixed_inbound) {
            return {{}, settings.spmode_vpn ? QString() : QObject::tr("Request with proxy but the mixed inbound is disabled and Tun mode is off.")};
        }
        QNetworkProxy proxy(QNetworkProxy::HttpProxy, LocalNetwork::InboundConnectHost(), static_cast<quint16>(settings.inbound_socks_port));
        if (settings.inbound_auth) {
            proxy.setUser(settings.inbound_user);
            proxy.setPassword(settings.inbound_pass);
        }
        return {proxy, {}};
    }
}
