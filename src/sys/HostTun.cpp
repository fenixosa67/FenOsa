// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/HostTun.hpp"

#include <QFileInfo>
#include <QHostAddress>
#include <QNetworkInterface>
#include <QTcpServer>

#include <algorithm>

namespace Sys::HostTun {
    namespace {
        bool hasFlags(const QNetworkInterface &network, QNetworkInterface::InterfaceFlags wanted) { return (network.flags() & wanted) == wanted; }

        QString sameNameInTheWay() {
            [[maybe_unused]] const auto tun = QLatin1String(kTunName);
#if defined(Q_OS_LINUX)
            // The interface disappears together with the program that made it, so one that is there is in use.
            if (QFileInfo::exists(QStringLiteral("/sys/class/net/") + tun)) return tun;
#elif defined(Q_OS_WIN)
            // Windows keeps "fenosa-tun 2" and the like after a crash; those are switched off.
            for (const auto &network : QNetworkInterface::allInterfaces()) {
                const bool ours = network.humanReadableName().startsWith(tun, Qt::CaseInsensitive)
                    || network.name().startsWith(tun, Qt::CaseInsensitive);
                if (ours && hasFlags(network, QNetworkInterface::IsUp | QNetworkInterface::IsRunning)) return network.humanReadableName();
            }
#endif
            return {};
        }

        QNetworkInterface networkWith(const QHostAddress &address) {
            const auto networks = QNetworkInterface::allInterfaces();
            const auto found = std::ranges::find_if(networks, [&](const QNetworkInterface &network) {
                if (!hasFlags(network, QNetworkInterface::IsUp) || hasFlags(network, QNetworkInterface::IsLoopBack)) return false;
                const auto entries = network.addressEntries();
                return std::ranges::any_of(entries, [&](const QNetworkAddressEntry &entry) {
                    return entry.ip().isEqual(address, QHostAddress::ConvertV4MappedToIPv4);
                });
            });
            return found == networks.end() ? QNetworkInterface() : *found;
        }

        // A port that may not be opened for some other reason says nothing about a second FenOsa.
        bool portInUse(int port) {
            QTcpServer server;
            return !server.listen(QHostAddress::LocalHost, quint16(port)) && server.serverError() == QAbstractSocket::AddressInUseError;
        }

        QString addressInTheWay(const QHostAddress &address) {
            const auto network = networkWith(address);
            if (!network.isValid()) return {};
            // Network cards, bridges and containers call themselves Ethernet, other people's tunnels do not.
            const bool local = network.type() == QNetworkInterface::Ethernet || network.type() == QNetworkInterface::Wifi;
            const auto text = local ? QStringLiteral("the Tun address %1 is already used by the network interface %2 (a LAN, bridge or container "
                                                     "network such as Docker's); set tun_ipv4_cidr to an unused range (fenosactl settings set "
                                                     "tun_ipv4_cidr=CIDR)")
                                    : QStringLiteral("the Tun address %1 is already on the network interface %2: another FenOsa or VPN runs on this "
                                                     "computer; stop it or change tun_ipv4_cidr");
            return text.arg(address.toString(), network.humanReadableName());
        }
    }

    QString Conflict(const QString &tunIPv4Cidr, int dnsInPort) {
        if (const auto name = sameNameInTheWay(); !name.isEmpty()) {
            return QStringLiteral("the network interface %1 already exists: another FenOsa (or another program) runs Tun on this computer").arg(name);
        }
        const QHostAddress address(tunIPv4Cidr.section(u'/', 0, 0).trimmed());
        if (address.protocol() == QAbstractSocket::IPv4Protocol) {
            if (const auto problem = addressInTheWay(address); !problem.isEmpty()) return problem;
        }
        if (dnsInPort > 0 && dnsInPort <= 65535 && portInUse(dnsInPort)) {
            return QStringLiteral("port %1 on 127.0.0.1 (the core's DNS server, dns_in_port) is in use (another FenOsa?); stop that program or "
                                  "change dns_in_port")
                .arg(dnsInPort);
        }
        return {};
    }
}
