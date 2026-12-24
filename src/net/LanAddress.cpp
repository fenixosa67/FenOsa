// FenOsa · 2026-12-23 · GPL-3.0
#include "include/net/LocalNetwork.h"

#include <algorithm>
#include <tuple>

using namespace Qt::StringLiterals;

namespace LocalNetwork {
    namespace {
        bool isTunnel(const Adapter &adapter) {
            // Windows names a device after its type and number, so there the label tells. It adds a number to the label of an
            // adapter that outlived a crash: "fenosa-tun 2".
            if (adapter.label.startsWith("fenosa-tun"_L1, Qt::CaseInsensitive)) return true;
            const QLatin1StringView beginnings[] = {"fenosa-tun"_L1, "utun"_L1, "tun"_L1, "tap"_L1, "wg"_L1, "ppp"_L1, "zt"_L1};
            return std::ranges::any_of(beginnings, [&](auto text) { return adapter.name.startsWith(text, Qt::CaseInsensitive); });
        }

        // The switches of virtual machines look like ordinary network cards. They only go behind the real ones: with an external
        // Hyper-V switch the virtual card is the one in the network.
        bool isVirtual(const Adapter &adapter) {
            const QLatin1StringView marks[] = {"vethernet"_L1, "virtualbox"_L1, "vmware"_L1, "vmnet"_L1, "hyper-v"_L1, "docker"_L1,
                                               "wsl"_L1, "npcap"_L1, "bluetooth"_L1, "virbr"_L1, "veth"_L1};
            return adapter.type == QNetworkInterface::Virtual || std::ranges::any_of(marks, [&](auto mark) {
                return adapter.name.contains(mark, Qt::CaseInsensitive) || adapter.label.contains(mark, Qt::CaseInsensitive);
            });
        }

        bool isHomeAddress(const QHostAddress &address) {
            if (address.protocol() == QAbstractSocket::IPv6Protocol) return address.isUniqueLocalUnicast();
            static const std::pair<QHostAddress, int> ranges[] = {{QHostAddress(u"10.0.0.0"_s), 8}, {QHostAddress(u"172.16.0.0"_s), 12},
                                                                  {QHostAddress(u"192.168.0.0"_s), 16}};
            return std::ranges::any_of(ranges, [&](const auto &range) { return address.isInSubnet(range.first, range.second); });
        }
    }

    QString PlainAddress(QHostAddress address) {
        address.setScopeId({});
        return address.toString();
    }

    QString PickLanAddress(const QList<Adapter> &adapters, const QString &outgoing, QString &last) {
        // Better ones come first; IPv4 always wins, so that only a network without it gets an IPv6 address.
        using Choice = std::tuple<bool, bool, bool, bool, int, QString>;
        QList<Choice> choices;
        for (const auto &adapter : adapters) {
            constexpr auto working = QNetworkInterface::IsUp | QNetworkInterface::IsRunning;
            if ((adapter.flags & working) != working || (adapter.flags & (QNetworkInterface::IsLoopBack | QNetworkInterface::IsPointToPoint))) continue;
            if (isTunnel(adapter)) continue;
            const bool isCard = adapter.type == QNetworkInterface::Ethernet || adapter.type == QNetworkInterface::Wifi;
            for (const auto &address : adapter.addresses) {
                if (address.isNull() || address.isLoopback() || address.isLinkLocal() || address.isMulticast()) continue;
                choices.emplaceBack(address.protocol() != QAbstractSocket::IPv4Protocol, isVirtual(adapter), !isHomeAddress(address), !isCard,
                                    adapter.index, PlainAddress(address));
            }
        }
        if (choices.isEmpty()) return {};

        const auto best = std::ranges::min(choices);
        const auto offered = [&](const QString &address) {
            return std::ranges::any_of(choices, [&](const Choice &c) { return std::get<0>(c) == std::get<0>(best) && std::get<5>(c) == address; });
        };
        if (offered(outgoing)) last = outgoing;
        const auto picked = offered(last) ? last : std::get<5>(best);
        return picked.contains(u':') ? u'[' + picked + u']' : picked;
    }
}
