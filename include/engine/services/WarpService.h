// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/services/ServiceTypes.h"

#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

// WARP as the way out, for the control API. Main thread only.
namespace Engine::WarpService {
    inline constexpr auto kTermsUrl = "https://www.cloudflare.com/application/terms/";

    // wireguard, amnezia or masque
    bool IsMode(const QString &mode);

    struct Status {
        bool enabled = false;
        QString mode;
        bool configured = false; // there is a device for the mode
        QString endpoint;        // of the mode
        QStringList addresses;   // of the mode
        bool termsAccepted = false;
        bool registering = false;
    };
    Status Current();

    // A last question before something is saved: its answer, if there is one, is the refusal.
    using Guard = std::function<std::optional<ServiceError>()>;

    struct Change {
        std::optional<bool> enabled;
        std::optional<QString> mode;
    };
    struct ChangeResult {
        bool changed = false;
        bool restartNeeded = false;
    };
    std::optional<ServiceError> Apply(const Change &change, const Guard &beforeWrite, ChangeResult *result);

    struct RegisterResult {
        std::optional<ServiceError> error; // then nothing was saved
        bool restartNeeded = false;
    };
    // Gets a new device from Cloudflare in the background, saves it for the mode and makes that the mode. Cloudflare's terms have
    // to be accepted, now or before. Returns why it does not begin; if it does, `done` gets the outcome.
    std::optional<ServiceError> Register(const QString &mode, bool acceptTerms, const Guard &beforeStore,
                                         const std::function<void(const RegisterResult &)> &done);
}
