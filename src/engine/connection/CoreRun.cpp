// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/connection/CoreRun.h"

#include "include/api/RPC.h"
#include "include/base/Json.h"
#include "include/base/UserLog.h"
#include "include/configs/ConfigBuild.h"
#include "include/database/DatabaseManager.h"
#include "include/database/entities/Profile.h"
#include "include/engine/EngineText.h"
#include "include/engine/services/AssetUpdates.h"
#include "include/sys/KillSwitch.hpp"

#include <QJsonObject>

#include <algorithm>

namespace Engine::CoreRun {
    namespace {
        std::string packed(const QJsonObject &config) {
            return QJsonObject2QString(config, true).toStdString();
        }

        // With an auto-selector, Xray only starts when a member that needs it is used, and is put to sleep after a while.
        void letXraySleep(libcore::LoadConfigReq &request, const Configs::BuildConfigResult &config) {
            if (config.autoSelectors.isEmpty()) return;
            const auto &owner = config.autoSelectors.first().profile;
            const auto *selector = owner != nullptr ? owner->AutoSelector() : nullptr;
            if (selector == nullptr) return;
            constexpr int shortestSleepSec = 120;
            request.xray_lazy_start = true;
            // Longer than a round of checks takes to come round again: each round would start it anew otherwise.
            request.xray_idle_seconds = std::max(shortestSleepSec, selector->intervalSec * 2);
            request.xray_full_idle_seconds = 0; // these stay up
        }

        libcore::LoadConfigReq requestFor(const Configs::BuildConfigResult &config) {
            libcore::LoadConfigReq request;
            request.core_config = packed(config.coreConfig);
            request.tun_ipv4_cidr = config.tunIPv4CIDR.toStdString();
            request.xray_config = packed(config.xrayConfig);
            request.need_xray = !config.xrayConfig.isEmpty();
            for (const auto &full : config.xrayFullConfigs) request.xray_full_configs.push_back(full.toStdString());
            if (request.need_xray || !request.xray_full_configs.empty()) {
                request.xray_outbound_dns_strategy = config.xrayDnsStrategy.toStdString();
                letXraySleep(request, config);
            }
            const auto &extra = *config.extraCoreData;
            if (!extra.path.isEmpty()) {
                request.need_extra_process = true;
                request.extra_process_path = extra.path.toStdString();
                request.extra_process_args = extra.args.toStdString();
                request.extra_process_conf = extra.config.toStdString();
                request.extra_no_out = extra.noLog;
            }
            const auto &allowed = Configs::Settings();
            request.memory_mib = allowed.core_memory_unlimited ? 0 : allowed.core_memory_mib;
            request.tcp_connections = allowed.tcp_connection_limit;
            request.udp_connections = allowed.udp_connection_limit;
            // Left at the usual time, every protocol keeps to its own.
            if (allowed.connection_idle_seconds != Configs::defaultConnectionIdleSeconds) request.connection_idle_seconds = allowed.connection_idle_seconds;
            return request;
        }

        // By the words of the core's message; it has no codes for these.
        StartOutcome kindOf(const QString &error) {
            if (error.contains(QLatin1String("Fwpm"), Qt::CaseInsensitive)) return StartOutcome::StrictRouteUnavailable;
            if (error.contains(QLatin1String("configure tun interface"))) return StartOutcome::TunFailed;
            return StartOutcome::StartFailed;
        }
    }

    Launched Start(const Launch &launch, const PolicyRef &policy) {
        const auto &extraCore = launch.config->extraCoreData->path;
        if (!extraCore.isEmpty() && !Sys::KillSwitch::instance()->permitExtraCore(extraCore)) {
            LogForUser(EngineText::tr("[Kill switch] The extra core %1 could not be allowed through the kill switch.").arg(extraCore));
            return {StartOutcome::ExtraCoreBlocked, {}};
        }

        bool answered = false;
        const QString error = API::defaultClient->Start(&answered, requestFor(*launch.config));
        if (!answered) return {StartOutcome::CoreUnavailable, {}};
        if (error.isEmpty()) return {};
        if (AssetUpdates::HandleXrayGeoError(policy, error, launch.profile->outbound->titleWithType(), launch.interactive,
                                             launch.geoFilesInstalled)) {
            return {StartOutcome::GeoAssetsMissing, error};
        }
        return {kindOf(error), error};
    }

    Stopped Stop(int timeoutMs) {
        bool answered = false;
        const QString error = API::defaultClient->Stop(&answered, timeoutMs);
        if (!answered) return {false, {}};
        return {error.isEmpty(), error};
    }
}
