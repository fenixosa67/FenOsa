// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Rights.h"

#ifdef Q_OS_LINUX
#include "include/engine/headless/preflight/CoreReport.h"
#include "include/engine/headless/preflight/Paths.h"

namespace Headless::Preflight {
    namespace {
        QString orUnsaid(const QString &detail) {
            return detail.isEmpty() ? QStringLiteral("the core could not tell") : detail;
        }

        QString setuidCommand(const CoreReport &core) {
            return QStringLiteral("sudo chown root:root %1 && sudo chmod u+s %1").arg(forCommand(core.program()));
        }

        void add(Ability &ability, const QString &problem, const QStringList &fixes) {
            ability.state = Ability::State::Missing;
            if (!ability.why.isEmpty()) ability.why += QStringLiteral("; ");
            ability.why += problem;
            ability.fixes += fixes;
        }

        void addMissingRoot(Ability &ability, const CoreReport &core) {
            if (core.number("euid") == 0) {
                return add(ability, QStringLiteral("the core runs as root without CAP_NET_ADMIN"), {QStringLiteral("in a container: --cap-add NET_ADMIN")});
            }
            add(ability, QStringLiteral("the core does not run as root"),
                rightsFixes({QStringLiteral("run FenOsa as root (a root systemd unit), or make the core setuid root: ") + setuidCommand(core)}));
            if (core.flag("net_admin") == true) {
                ability.fixes << QStringLiteral("a unit that grants capabilities instead of root cannot use it");
            }
        }

        void addMissingNftables(Ability &ability, const QString &error) {
            const auto detail = error.isEmpty() ? QString() : QStringLiteral(" (") + error + QLatin1Char(')');
            add(ability, QStringLiteral("nftables does not work") + detail, {QStringLiteral("sudo modprobe nf_tables (the kernel needs nftables support)")});
        }

        QString nftablesNote(const CoreReport &core) {
            if (core.flag("nftables") == true) return QStringLiteral(", nftables works");
            const auto error = core.text("nftables_error");
            return error.isEmpty() ? QString() : QStringLiteral(", nftables not checked: ") + error;
        }
    } // namespace

    Ability tunAbility(const CoreReport &core) {
        if (!core.hasAnswers()) return uncheckedAbility();
        const auto device = core.flag("tun_device");
        const auto admin = core.flag("net_admin");
        const auto detail = core.text("detail");
        Ability tun;
        if (device == false) {
            const bool saysWhy = detail.startsWith(QLatin1String("cannot open "));
            add(tun, saysWhy ? QStringLiteral("the core ") + detail : QStringLiteral("the core cannot open /dev/net/tun"),
                {QStringLiteral("sudo modprobe tun; in a container: --device /dev/net/tun")});
        }
        if (admin == false) {
            const auto capabilities = QStringLiteral("sudo setcap cap_net_admin,cap_net_raw,cap_net_bind_service,cap_sys_ptrace,cap_dac_read_search+ep ");
            add(tun, QStringLiteral("the core lacks CAP_NET_ADMIN"),
                rightsFixes({capabilities + forCommand(core.program()), QStringLiteral("or make the core setuid root: ") + setuidCommand(core)}));
            tun.fixes << QStringLiteral("in a container: --cap-add NET_ADMIN");
        }
        if (tun.state == Ability::State::Missing) return tun;
        if (device == true && admin == true) {
            return {Ability::State::Present, QStringLiteral("the core opens /dev/net/tun and has CAP_NET_ADMIN"), {}};
        }
        return {Ability::State::Unknown, orUnsaid(detail), {}};
    }

    // The guard looks at the user of a connection, so it needs a core that is root, not only one with the right for Tun.
    Ability killSwitchAbility(const CoreReport &core) {
        if (!core.hasAnswers()) return uncheckedAbility();
        Ability guard;
        if (core.flag("kill_switch_privilege") == false) addMissingRoot(guard, core);
        if (core.flag("nftables") == false) addMissingNftables(guard, core.text("nftables_error"));
        if (guard.state == Ability::State::Missing) return guard;
        if (core.flag("kill_switch_privilege") == true) {
            return {Ability::State::Present, QStringLiteral("the core runs as root with CAP_NET_ADMIN") + nftablesNote(core), {}};
        }
        return {Ability::State::Unknown, orUnsaid(core.text("detail")), {}};
    }
} // namespace Headless::Preflight
#endif
