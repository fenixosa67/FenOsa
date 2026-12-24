// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <QStringList>

namespace Headless::Preflight {
    class CoreReport;

    // Whether the core can do something that needs special rights, and what gives them to it. Each system has its own rules:
    // RightsLinux.cpp, RightsMacOS.cpp, RightsWindows.cpp; for any other see RightsElsewhere.cpp.
    struct Ability {
        enum class State {
            Present,
            Missing,
            Unknown,   // the core could not find out
            Unchecked, // nobody was asked
        };

        State state = State::Unchecked;
        QString why;
        QStringList fixes;
    };

    Ability tunAbility(const CoreReport &core);
    Ability killSwitchAbility(const CoreReport &core);

    // Because the core has not answered.
    Ability uncheckedAbility();
    // The commands that give the core its rights. A package may know a better way for its system, which then takes their place.
    QStringList rightsFixes(const QStringList &commands);
} // namespace Headless::Preflight
