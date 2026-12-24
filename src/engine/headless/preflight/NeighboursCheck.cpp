// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Checks.h"
#include "include/engine/headless/preflight/Paths.h"
#include "include/sys/HostPresence.hpp"
#include "include/sys/HostTun.hpp"

#include <QDir>
#include <QNetworkInterface>

#include <algorithm>

namespace Headless::Preflight {
    namespace {
        bool isSameFolder(const QString &one, const QString &other) {
#ifdef Q_OS_WIN
            constexpr auto letters = Qt::CaseInsensitive;
#else
            constexpr auto letters = Qt::CaseSensitive;
#endif
            return QDir::cleanPath(one).compare(QDir::cleanPath(other), letters) == 0;
        }

        Finding findOtherHeadless(const QString &root) {
            const auto other = Sys::HostPresence::OtherHeadless();
            if (!other) return {Verdict::Info, QStringLiteral("host: no other headless FenOsa on this computer"), {}};
            const auto pid = QString::number(other->pid);
            if (isSameFolder(other->dataDir, root)) {
                return {Verdict::Info, QStringLiteral("host: the headless FenOsa of this data dir runs (PID %1)").arg(pid), {}};
            }
            return {Verdict::Info,
                    QStringLiteral("host: another headless FenOsa runs on this computer (PID %1, data dir %2, version %3); only one FenOsa can "
                                   "run Tun at a time").arg(pid, shown(other->dataDir), other->version),
                    {}};
        }

        bool isOurTun(const QNetworkInterface &network) {
            const QLatin1String name(Sys::HostTun::kTunName);
            // By the name, because Windows does not always tell that it is a Tun.
            return network.name().startsWith(name, Qt::CaseInsensitive) || network.humanReadableName().startsWith(name, Qt::CaseInsensitive);
        }

        bool isActiveWith(const QNetworkInterface &network, const QHostAddress &address) {
            if (!network.flags().testFlag(QNetworkInterface::IsUp) || network.flags().testFlag(QNetworkInterface::IsLoopBack)) return false;
            const auto entries = network.addressEntries();
            return std::any_of(entries.begin(), entries.end(), [&](const QNetworkAddressEntry &entry) {
                return entry.ip().isEqual(address, QHostAddress::ConvertV4MappedToIPv4);
            });
        }

        // The local network, or one of virtual machines or containers, that has the address of our Tun. Empty: there is none,
        // or a VPN has the address.
        QString localNetworkWith(const QString &tunRange) {
            const QHostAddress address(tunRange.section(QLatin1Char('/'), 0, 0).trimmed());
            if (address.protocol() != QAbstractSocket::IPv4Protocol) return {};
            const auto networks = QNetworkInterface::allInterfaces();
            const auto found = std::find_if(networks.begin(), networks.end(), [&](const QNetworkInterface &one) { return isActiveWith(one, address); });
            if (found == networks.end() || isOurTun(*found)) return {};
            const bool isLocal = found->type() == QNetworkInterface::Ethernet || found->type() == QNetworkInterface::Wifi;
            return isLocal ? found->humanReadableName() : QString();
        }

        Finding findTunRival(const QString &tunRange, const Owner &owner) {
            const auto conflict = Sys::HostTun::Conflict(tunRange, 0);
            if (conflict.isEmpty()) {
                return {Verdict::Ok, QStringLiteral("Tun owner: nothing else uses %1 or %2").arg(QLatin1String(Sys::HostTun::kTunName), tunRange), {}};
            }
            const auto subject = QStringLiteral("Tun owner: ") + conflict;
            if (const auto network = localNetworkWith(tunRange); !network.isEmpty()) {
                return {Verdict::Warning, subject,
                        {network + QStringLiteral(" is a LAN, bridge or container network (such as Docker's), not a VPN: fenosactl settings set "
                                                  "tun_ipv4_cidr=CIDR with a range no network interface here uses")}};
            }
            const auto pid = QString::number(owner.pid);
            if (owner.hasStatus && owner.runsTun) return {Verdict::Info, subject + QStringLiteral(" (%1, PID %2, runs Tun)").arg(owner.who, pid), {}};
            if (!owner.hasStatus && owner.pid > 0) return {Verdict::Info, subject + QStringLiteral(" (perhaps %1, PID %2)").arg(owner.who, pid), {}};
            return {Verdict::Warning, subject,
                    {QStringLiteral("stop the other FenOsa or VPN before turning Tun on; when it only holds the Tun address, fenosactl settings set "
                                    "tun_ipv4_cidr=CIDR also works")}};
        }
    } // namespace

    void checkNeighbours(Survey &survey) {
        survey.report.add(findOtherHeadless(survey.subject.folder.root.absolutePath()));
        survey.report.add(findTunRival(survey.settings.vpn_tun_ipv4_cidr, survey.owner));
    }
} // namespace Headless::Preflight
