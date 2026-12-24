// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/connection/TunAccess.h"

#include "include/api/remote/Server.hpp"
#include "include/base/Log.h"
#include "include/database/DatabaseManager.h"
#include "include/session/Core.h"
#include "include/sys/HostPresence.hpp"
#include "include/sys/HostTun.hpp"

#include <QCoreApplication>
#include <QHostAddress>

#include <utility>

namespace Engine {
    using Configs::Settings;

    QString TunAccess::heldByAnother(bool ownRuns) {
        constexpr int goodForMs = 5000;
        const auto &cidr = Settings().vpn_tun_ipv4_cidr;
        const int dnsPort = ownRuns ? 0 : Settings().core_dns_in_port;
        const auto question = QStringLiteral("%1|%2").arg(cidr).arg(dnsPort);
        if (m_answerIsGood.hasExpired() || question != m_question) {
            m_answer = lookForAnother(cidr, dnsPort);
            m_question = question;
            m_answerIsGood.setRemainingTime(goodForMs);
        }
        return m_answer;
    }

    QString TunAccess::lookForAnother(const QString &cidr, int dnsPort) const {
        if (m_options.headless) return Sys::HostTun::Conflict(cidr, dnsPort);
        const auto other = Sys::HostPresence::OtherHeadless();
        if (!other) return {};
        return QCoreApplication::translate("Engine::ConnectionManager",
                                           "A background FenOsa (PID %1) owns Tun on this computer; stop it or use fenosactl.")
            .arg(other->pid);
    }

    bool TunAccess::isPrivileged() const {
        if (const auto known = Core::IsPrivileged()) return *known;
        return m_options.blockingPrivilegeCheck && Core::AskIsPrivileged();
    }

    QString TunAccess::WhyCoreCannot(bool canGainRights) {
        const auto rights = Core::Rights();
        if (!rights || (canGainRights && !rights->privileged)) return {};
        const bool noDevice = rights->tunDevice == false;
        const bool noAdmin = rights->netAdmin == false;
        if (!noDevice && !noAdmin) return {};
        if (!rights->detail.isEmpty()) return rights->detail;
        return noDevice ? QStringLiteral("the core cannot open /dev/net/tun") : QStringLiteral("the core lacks CAP_NET_ADMIN");
    }

    void TunAccess::WarnAboutApiClients() {
#ifdef Q_OS_LINUX
        static bool warnedOfRedirect = false;
        static bool warnedOfIpv6 = false;
        const auto api = RemoteApi::Server::instance()->lastResult();
        if (api.state != RemoteApi::ApplyResult::State::Listening || api.address.isLoopback()) return;
        if (!Settings().vpn_auto_redirect && !std::exchange(warnedOfRedirect, true)) {
            LOG_WARN(QStringLiteral("[Tun] replies to API clients outside the bypassed address ranges go into the tunnel; remote API "
                                    "clients may lose the connection. From this host: fenosactl tun off (after eval \"$(FenOsa "
                                    "--headless --print-connection)\"), or restart with --no-resume"));
        }
        const auto protocol = api.address.protocol();
        const bool hearsIpv6 = protocol == QHostAddress::IPv6Protocol || protocol == QHostAddress::AnyIPProtocol;
        const bool dropsIpv6 = Settings().vpn_strict_route && !Settings().vpn_ipv6;
        if (hearsIpv6 && dropsIpv6 && !std::exchange(warnedOfIpv6, true)) {
            LOG_WARN(QStringLiteral("[Tun] strict route without Tun IPv6 drops IPv6 API clients while Tun runs; set tun_ipv6 or listen "
                                    "on IPv4"));
        }
#endif
    }
}
