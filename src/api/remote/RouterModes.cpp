// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/api/remote/RouterViews.hpp"
#include "include/database/DatabaseManager.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/EngineControl.h"
#include "include/session/Core.h"

// PUT /v1/modes: Tun Mode and the system proxy.
namespace RemoteApi {
    namespace {
        constexpr int modesWaitSeconds = 30;
        constexpr int tunDeviceWaitMs = 1000;

        QString missingTunRights() {
            const auto rights = Core::Rights();
            const bool coreIsShort = rights && (rights->tunDevice == false || rights->netAdmin == false) && !rights->detail.isEmpty();
            if (!coreIsShort) return QStringLiteral("Tun needs privileges that FenOsa does not have; grant them in FenOsa once");
            // It has all the rights already, so granting them again would not help.
            if (rights->privileged) return QStringLiteral("Tun cannot work with FenOsa's core: %1").arg(rights->detail);
            return QStringLiteral("Tun needs privileges that FenOsa does not have (%1); grant them in FenOsa once").arg(rights->detail);
        }

        // Why Tun Mode cannot be turned on now.
        std::optional<Response> tunObstacle(Engine::EngineControl &engine) {
            Core::RecheckTunDevice(tunDeviceWaitMs);
            const bool asksForRights = !Configs::dataManager->settingsRepo->disable_privilege_req;
            if (asksForRights && (!engine.tunPrivileged() || Views::tunCapability() == QJsonValue(false))) {
                return Response::Error(412, QStringLiteral("needs_privileges"), missingTunRights());
            }
            const auto conflict = engine.tunBlockedReason();
            return conflict.isEmpty() ? std::nullopt : std::optional(Response::Error(409, QStringLiteral("tun_conflict"), conflict));
        }
    }

    std::optional<Response> Handlers::putModes(Desk &desk, const Call &call) {
        BodyReader body(call.request, BodyReader::Body::Optional);
        const auto tun = body.boolean(QStringLiteral("tun"));
        const auto proxy = body.boolean(QStringLiteral("system_proxy"));
        const auto patience = body.patience(true, modesWaitSeconds);
        if (body.failed()) return body.error();

        auto &engine = desk.engine;
        const auto &settings = *Configs::dataManager->settingsRepo;
        if (proxy == true && !engine.systemProxySupported()) {
            return Response::Error(409, QStringLiteral("system_proxy_unsupported"),
                                   QStringLiteral("Headless FenOsa does not set the system proxy; point applications at its inbound"));
        }
        const bool proxyChanges = proxy.has_value() && *proxy != settings.spmode_system_proxy;
        const bool tunChanges = tun.has_value() && *tun != settings.spmode_vpn;
        // Tun Mode that could not come back after a start is off already but would be tried again. "Off" ends that too.
        const bool forgetsHeldTun = tun == false && !tunChanges && engine.tunRestoreHeld();
        const auto forgetHeldTun = [&engine] { engine.setTun(false, {.interactive = false, .restart = false}); };
        if (!proxyChanges && !tunChanges) {
            if (forgetsHeldTun) forgetHeldTun();
            return desk.connector.done();
        }

        if (proxyChanges && *proxy && settings.disable_mixed_inbound) {
            return Response::Error(409, QStringLiteral("mixed_inbound_disabled"),
                                   QStringLiteral("The system proxy needs FenOsa's mixed inbound, which is turned off"));
        }
        if (tunChanges && *tun) {
            if (const auto obstacle = tunObstacle(engine)) return obstacle;
        }
        if (desk.connector.isBusy()) return Answers::connectionBusy();

        return desk.connector.change(patience, call.respond, [&](quint64 serial) {
            if (forgetsHeldTun) forgetHeldTun();
            // The proxy first and, when Tun Mode changes too, without a restart: the one for Tun Mode is enough for both.
            bool restarted = false;
            if (proxyChanges) restarted = engine.setSystemProxy(*proxy, {.interactive = false, .restart = !tunChanges, .restartSerial = serial});
            if (tunChanges && engine.setTun(*tun, {.interactive = false, .restartSerial = serial})) restarted = true;
            return restarted;
        });
    }
}
