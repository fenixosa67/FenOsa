// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Checks.h"
#include "include/engine/headless/preflight/Rights.h"
#include "include/session/Core.h"

namespace Headless::Preflight {
    namespace {
        // note: the end of the line. For Tun it matters only when something is wrong.
        Finding describe(const QString &subject, const Ability &ability, const QString &note, const QString &noteWhenMissing) {
            switch (ability.state) {
                case Ability::State::Present:
                    return {Verdict::Ok, QStringLiteral("%1: available (%2)").arg(subject, ability.why) + note, {}};
                case Ability::State::Missing:
                    return {Verdict::Warning, QStringLiteral("%1: unavailable: ").arg(subject) + ability.why + noteWhenMissing, ability.fixes};
                case Ability::State::Unknown:
                    return {Verdict::Info, QStringLiteral("%1: unknown (").arg(subject) + ability.why + QLatin1Char(')') + note, {}};
                case Ability::State::Unchecked:
                    break;
            }
            return {Verdict::Info, subject + QStringLiteral(": ") + ability.why + note, {}};
        }

        QString killSwitchNote(bool isOn, bool isOffForThisRun) {
            if (!isOn) return QStringLiteral("kill_switch is off in the settings");
            if (isOffForThisRun) return QStringLiteral("kill_switch is on in the settings, but --no-kill-switch turns it off for this run");
            return QStringLiteral("kill_switch is on in the settings, so profiles stay refused until this is fixed or kill_switch is turned off");
        }
    } // namespace

    void checkCore(Survey &survey) {
        survey.core = CoreReport::ask(Core::ProgramPath(), survey.subject.env);
        survey.report.add(survey.core.finding());
    }

    // Without it everything else still works, so this is never a failure.
    void checkTun(Survey &survey) {
        const auto note = survey.settings.remember_tun
                              ? QStringLiteral("; the remembered Tun mode will not come back at start (degraded: tun_unavailable)")
                              : QString();
        survey.report.add(describe(QStringLiteral("Tun"), tunAbility(survey.core), {}, note));
    }

    void checkKillSwitch(Survey &survey) {
        const auto note = QStringLiteral("; ") + killSwitchNote(survey.settings.kill_switch, survey.subject.options.killSwitchOff);
        survey.report.add(describe(QStringLiteral("kill switch"), killSwitchAbility(survey.core), note, note));
    }
} // namespace Headless::Preflight
