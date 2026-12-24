// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Rights.h"

namespace Headless::Preflight {
    Ability uncheckedAbility() {
        return {Ability::State::Unchecked, QStringLiteral("not checked (the core did not report)"), {}};
    }

    QStringList rightsFixes(const QStringList &commands) {
#ifdef FENOSA_ELEVATION_HINT
        Q_UNUSED(commands)
        return {QStringLiteral(FENOSA_ELEVATION_HINT)};
#else
        return commands;
#endif
    }

#if !defined(Q_OS_LINUX) && !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
    Ability tunAbility(const CoreReport &) {
        return {Ability::State::Unchecked, QStringLiteral("not checked on this OS"), {}};
    }

    Ability killSwitchAbility(const CoreReport &) {
        return {Ability::State::Unchecked, QStringLiteral("not supported on this OS"), {}};
    }
#endif
} // namespace Headless::Preflight
