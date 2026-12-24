// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/SettingsRegistry.h"

#include "include/api/remote/Overlay.hpp"
#include "include/base/Net.h"
#include "include/database/SettingsValues.h"
#include "include/engine/services/ServiceAnswers.h"

#include <algorithm>
#include <vector>

using namespace Qt::StringLiterals;

namespace Engine::SettingsRegistry {
    namespace {
        using Configs::SettingsValues;

        std::optional<int> inUse(bool isOn, int port) { return isOn ? std::optional(port) : std::nullopt; }

        std::optional<int> ownApiPort(const SettingsValues &values) {
            // Without a window the command line has the last word on it.
            if (RemoteApi::CurrentOverlay().headless) {
                const auto config = RemoteApi::EffectiveConfig().config;
                return inUse(config.enabled, config.port);
            }
            return inUse(values.remote_api_enable, IsValidPort(values.remote_api_port) ? values.remote_api_port : RemoteApi::kDefaultPort);
        }

        struct Listener {
            QString what;
            QString saved;     // the setting in the database
            QString inApi;     // the setting of the control API; none for that API itself
            int SettingsValues::*port;
            std::optional<int> (*portInUse)(const SettingsValues &);
        };

        const std::vector<Listener> &listeners() {
            using S = SettingsValues;
            static const std::vector<Listener> all{
                {u"the mixed inbound"_s, u"inbound_socks_port"_s, u"inbound_port"_s, &S::inbound_socks_port,
                 [](const S &values) {
                     const bool isOn = !values.disable_mixed_inbound && !values.random_inbound_port && values.inbound_socks_port > 0;
                     return inUse(isOn, values.inbound_socks_port);
                 }},
                {u"the core's DNS server"_s, u"core_dns_in_port"_s, u"dns_in_port"_s, &S::core_dns_in_port,
                 [](const S &values) { return inUse(values.core_dns_in_port > 0, values.core_dns_in_port); }},
                {u"the Clash API"_s, u"core_box_clash_api"_s, u"clash_api_port"_s, &S::core_box_clash_api,
                 [](const S &values) { return inUse(values.core_box_clash_api > 0, values.core_box_clash_api); }},
                {u"the sing-box API"_s, u"core_box_api_port"_s, u"singbox_api_port"_s, &S::core_box_api_port,
                 [](const S &values) { return inUse(values.core_box_api_port > 0, values.core_box_api_port); }},
                {u"the FenOsa API"_s, u"remote_api_port"_s, {}, &S::remote_api_port, ownApiPort},
            };
            return all;
        }

        ServiceError clashForApi(const Listener &one, const Listener &other, int port, bool isBackOn) {
            const auto otherName = other.inApi.isEmpty() ? other.what : u"%1 (%2)"_s.arg(other.what, other.inApi);
            if (isBackOn && one.port == &SettingsValues::inbound_socks_port) {
                return BadRequest(u"\"inbound_enabled\" would turn the mixed inbound on at port %1, which %2 already "
                                  "uses; choose a different inbound_port"_s.arg(QString::number(port), otherName));
            }
            return BadRequest(u"\"%1\" %2 is already used by %3; choose a different port"_s
                                  .arg(one.inApi.isEmpty() ? one.saved : one.inApi, QString::number(port), otherName));
        }

        ServiceError clashInWindow(const Listener &one, const Listener &other, int port, bool isBackOn) {
            const auto otherName = u"%1 (%2)"_s.arg(other.what, other.saved);
            const auto message = isBackOn ? u"Turning %1 on at port %2 would clash with %3; choose a different %4"_s
                                                .arg(one.what, QString::number(port), otherName, one.saved)
                                          : u"\"%1\" %2 is already used by %3; choose a different port"_s
                                                .arg(one.saved, QString::number(port), otherName);
            return {400, u"port_conflict"_s, message};
        }
    }

    std::optional<ServiceError> PortConflict(const SettingsValues &current, const SettingsValues &next, bool apiNames) {
        for (const auto &one : listeners()) {
            const auto before = one.portInUse(current);
            const auto after = one.portInUse(next);
            if (!after || after == before) continue;
            const auto other = std::ranges::find_if(listeners(), [&](const Listener &listener) {
                return &listener != &one && listener.portInUse(next) == after;
            });
            if (other == listeners().end()) continue;
            // While it was off, something else could take the port that it still has in the settings.
            const bool isBackOn = !before && current.*one.port == next.*one.port;
            return apiNames ? clashForApi(one, *other, *after, isBackOn) : clashInWindow(one, *other, *after, isBackOn);
        }
        return std::nullopt;
    }
}
