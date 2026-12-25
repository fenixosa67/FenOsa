// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Rights.h"

#ifdef Q_OS_WIN
#include "include/session/Core.h"
#include "include/sys/CoreElevation.hpp"

namespace Headless::Preflight {
    namespace {
        // Tun and the kill switch need the same here, and we can tell without the core.
        Ability administratorRights(const QString &fix) {
            using Grant = Sys::CoreElevation::Status;
            if (Core::IsPrivileged().value_or(false)) return {Ability::State::Present, QStringLiteral("Feno runs elevated"), {}};
            Sys::CoreElevation::Renew();
            const auto grant = Sys::CoreElevation::CurrentStatus();
            if (grant == Grant::Granted) {
                return {Ability::State::Present, QStringLiteral("the core runs elevated through its scheduled task"), {}};
            }
            auto why = QStringLiteral("neither Feno nor its core runs elevated");
            if (grant == Grant::Stale) why += QStringLiteral(" (the core's grant predates an update and must be renewed)");
            return {Ability::State::Missing, why, {fix}};
        }
    } // namespace

    Ability tunAbility(const CoreReport &) {
        return administratorRights(QStringLiteral("grant the core administrator rights once from the Feno window (Tun mode asks for it), run "
                                                  "Feno from an elevated prompt, or as a Windows service (Feno --headless --service)"));
    }

    Ability killSwitchAbility(const CoreReport &) {
        return administratorRights(QStringLiteral("grant the core administrator rights once from the Feno window, run Feno elevated, or "
                                                  "as a Windows service (Feno --headless --service)"));
    }
} // namespace Headless::Preflight
#endif
