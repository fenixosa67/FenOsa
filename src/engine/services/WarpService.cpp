// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/WarpService.h"

#include "include/base/Threads.h"
#include "include/configs/generate.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/services/ServiceAnswers.h"
#include "include/engine/services/SettingsService.h"
#include "include/warp/WarpAccount.h"

#include <memory>

using namespace Qt::StringLiterals;

namespace Engine::WarpService {
    namespace {
        constexpr auto wireguard = "wireguard"_L1;
        constexpr auto amnezia = "amnezia"_L1;
        constexpr auto masque = "masque"_L1;

        bool isRegistering = false;

        bool isWayOut() { return Configs::ExitOf(Configs::Settings().exit_through) == Configs::ExitThrough::Warp; }

        std::optional<ServiceError> checkMode(const QString &mode) {
            if (IsMode(mode)) return std::nullopt;
            return BadRequest(u"Unknown WARP mode \"%1\"; use wireguard, amnezia or masque"_s.arg(mode));
        }

        std::optional<ServiceError> ask(const Guard &guard) { return guard ? guard() : std::nullopt; }

        // What Cloudflare gave us for one mode.
        struct Device {
            std::shared_ptr<Warp::Identity> identity;
            QStringList camouflage; // packets that amnezia sends ahead
            QString error;
        };

        Device requestDevice(const QString &mode) {
            Device device;
            device.identity = Warp::Register(mode == masque ? QString(masque) : QString(wireguard), &device.error);
            if (device.identity != nullptr && mode == amnezia) device.camouflage = Warp::MakeCamouflage(device.error);
            return device;
        }

        void save(const QString &mode, const Device &device) {
            auto &settings = Configs::Settings();
            const auto &identity = *device.identity;
            QStringList addresses;
            if (!identity.ipv4.isEmpty()) addresses << identity.ipv4.trimmed() + "/32"_L1;
            if (!identity.ipv6.isEmpty()) addresses << identity.ipv6.trimmed() + "/128"_L1;

            const bool isMasque = mode == masque;
            (isMasque ? settings.warp_masque_private_key : settings.warp_private_key) = identity.privateKey.trimmed();
            (isMasque ? settings.warp_masque_peer_public_key : settings.warp_public_key) = identity.peerPublicKey.trimmed();
            (isMasque ? settings.warp_masque_ep : settings.warp_ep) = identity.endpoint.trimmed();
            (isMasque ? settings.warp_masque_ifc_addrs : settings.warp_ifc_addrs) = addresses;
            if (!isMasque) {
                settings.warp_reserved.clear();
                for (const int byte : identity.reserved) settings.warp_reserved << QString::number(byte);
            }
            if (mode == amnezia) settings.warp_amnezia_packets = device.camouflage;
            settings.warp_mode = mode;
            settings.Save();
        }

        RegisterResult finish(const QString &mode, const Device &device, const Guard &beforeStore) {
            if (device.identity == nullptr || !device.error.isEmpty()) {
                return {.error = ServiceError{502, u"warp_failed"_s, device.error.isEmpty() ? u"The WARP registration failed"_s : device.error}};
            }
            if (auto refusal = ask(beforeStore)) return {.error = refusal};
            save(mode, device);
            return {.restartNeeded = isWayOut()};
        }
    }

    bool IsMode(const QString &mode) { return mode == wireguard || mode == amnezia || mode == masque; }

    Status Current() {
        const auto &settings = Configs::Settings();
        const bool isMasque = settings.warp_mode == masque;
        return {.enabled = isWayOut(),
                .mode = settings.warp_mode,
                .configured = Configs::WarpConfigured(settings.warp_mode),
                .endpoint = isMasque ? settings.warp_masque_ep : settings.warp_ep,
                .addresses = isMasque ? settings.warp_masque_ifc_addrs : settings.warp_ifc_addrs,
                .termsAccepted = settings.warp_tos_accepted,
                .registering = isRegistering};
    }

    std::optional<ServiceError> Apply(const Change &change, const Guard &beforeWrite, ChangeResult *result) {
        ENGINE_CHECK_MAIN_THREAD();
        if (change.mode) {
            if (auto refusal = checkMode(*change.mode)) return refusal;
        }
        const bool wasEnabled = isWayOut();
        const auto oldMode = Configs::Settings().warp_mode;
        const bool isEnabled = change.enabled.value_or(wasEnabled);
        const auto mode = change.mode.value_or(oldMode);
        if (isEnabled == wasEnabled && mode == oldMode) return std::nullopt;

        if (isEnabled && !Configs::WarpConfigured(mode)) {
            return ServiceError{409, u"warp_not_configured"_s, u"WARP has no device for the %1 mode yet; register one first"_s.arg(mode)};
        }
        if (auto refusal = ask(beforeWrite)) return refusal;
        auto refusal = SettingsService::Update([isEnabled, &mode](Configs::SettingsValues &values) {
            values.exit_through = Configs::ExitValue(isEnabled ? Configs::ExitThrough::Warp : Configs::ExitThrough::Server);
            values.warp_mode = mode;
        });
        if (!refusal) *result = {.changed = true, .restartNeeded = wasEnabled || isEnabled};
        return refusal;
    }

    std::optional<ServiceError> Register(const QString &mode, bool acceptTerms, const Guard &beforeStore,
                                         const std::function<void(const RegisterResult &)> &done) {
        ENGINE_CHECK_MAIN_THREAD();
        if (auto refusal = checkMode(mode)) return refusal;
        if (isRegistering) return ServiceError{409, u"busy"_s, u"Another WARP registration is running"_s};
        if (auto &settings = Configs::Settings(); !settings.warp_tos_accepted) {
            if (!acceptTerms) {
                return ServiceError{409, u"terms_required"_s,
                                    u"Registering a WARP device needs acceptance of Cloudflare's WARP terms: %1"_s.arg(QLatin1StringView(kTermsUrl))};
            }
            settings.warp_tos_accepted = true;
            settings.Save();
        }

        isRegistering = true;
        runOnNewThread([mode, beforeStore, done] {
            const auto device = requestDevice(mode);
            runOnUiThread([mode, beforeStore, done, device] {
                isRegistering = false;
                done(finish(mode, device, beforeStore));
            });
        });
        return std::nullopt;
    }
}
