// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Rights.h"

#ifdef Q_OS_MACOS
#include "include/engine/headless/preflight/CoreReport.h"
#include "include/engine/headless/preflight/Paths.h"

namespace Headless::Preflight {
    namespace {
        Ability withoutRoot(const CoreReport &core) {
            const auto setuid = QStringLiteral("sudo chown root:wheel %1 && sudo chmod u+s %1").arg(forCommand(core.program()));
            return {Ability::State::Missing, QStringLiteral("the core does not run as root"), rightsFixes({setuid})};
        }

        Ability withRoot() {
            return {Ability::State::Present, QStringLiteral("the core runs as root"), {}};
        }
    } // namespace

    Ability tunAbility(const CoreReport &core) {
        if (!core.hasAnswers()) return uncheckedAbility();
        return core.number("euid") == 0 ? withRoot() : withoutRoot(core);
    }

    Ability killSwitchAbility(const CoreReport &core) {
        if (!core.hasAnswers()) return uncheckedAbility();
        const auto privilege = core.flag("kill_switch_privilege");
        if (!privilege) return {Ability::State::Unknown, QStringLiteral("the core could not tell"), {}};
        return *privilege ? withRoot() : withoutRoot(core);
    }
} // namespace Headless::Preflight
#endif
