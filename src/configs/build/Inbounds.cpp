// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/build/Inbounds.h"

#include "include/base/Json.h"
#include "include/configs/build/Literals.h"
#include "include/configs/build/Tags.h"
#include "include/database/DatabaseManager.h"

namespace Configs::Building {
    using namespace Qt::StringLiterals;

    namespace {
        // The half of a range next to `address`/`bits`: the same with the last bit turned over.
        QString otherHalf(const QHostAddress &address, int bits) {
            QHostAddress half;
            if (address.protocol() == QAbstractSocket::IPv4Protocol) {
                const quint32 lastBit = 1U << (32 - bits);
                half = QHostAddress((address.toIPv4Address() ^ lastBit) & ~(lastBit - 1));
            } else {
                auto bytes = address.toIPv6Address();
                const int last = (bits - 1) / 8;
                const int lastBit = 0x80 >> ((bits - 1) % 8);
                bytes[last] = static_cast<quint8>((bytes[last] ^ lastBit) & ~(lastBit - 1));
                for (int i = last + 1; i < 16; ++i) bytes[i] = 0;
                half = QHostAddress(bytes);
            }
            return half.toString() + u'/' + QString::number(bits);
        }

        // Tun cannot take part of a left out range back, so such a range is written as the pieces around
        // the hole: halved again and again, each time without the half that has the hole.
        QStringList withoutRange(const QStringList &ranges, const QString &hole) {
            const auto cut = QHostAddress::parseSubnet(hole);
            if (cut.second < 0) return ranges;
            QStringList left;
            for (const auto &range: ranges) {
                const auto parsed = QHostAddress::parseSubnet(range);
                if (IsRangeInside(parsed, cut)) continue;
                if (!IsRangeInside(cut, parsed)) {
                    left.append(range);
                    continue;
                }
                for (int bits = parsed.second + 1; bits <= cut.second; ++bits) left.append(otherHalf(cut.first, bits));
            }
            return left;
        }

        // UDP has no end of its own. The usual time is that of the core as well.
        void setUdpIdleTime(QJsonObject &inbound) {
            const int seconds = Settings().connection_idle_seconds;
            if (seconds != defaultConnectionIdleSeconds) inbound.insert("udp_timeout"_L1, QString::number(seconds) + u's');
        }

        QJsonObject localProxy() {
            const auto &set = Settings();
            QJsonObject inbound{{"type"_L1, u"mixed"_s},
                                {"tag"_L1, Tag::MixedIn},
                                {"listen"_L1, set.inbound_address},
                                {"listen_port"_L1, set.inbound_socks_port}};
            if (set.inbound_auth) {
                inbound.insert("users"_L1, QJsonArray{QJsonObject{{"username"_L1, set.inbound_user}, {"password"_L1, set.inbound_pass}}});
            }
            setUdpIdleTime(inbound);
            return inbound;
        }

        // Addresses that rules send past the VPN need not enter Tun at all.
        QStringList directRanges(const QJsonArray &wanted) {
            QStringList ranges;
            for (const auto &item: wanted) {
                auto text = item.toString().trimmed();
                // The rule itself ignores the zone of a single IPv6 address.
                if (const auto zone = text.indexOf(u'%'); zone > 0 && !text.contains(u'/') && text.first(zone).contains(u':')) text.truncate(zone);
                if (const auto range = AsPrefix(text); !range.isEmpty()) ranges.append(range);
            }
            return ranges;
        }

        QJsonObject tunInbound(const Draft &draft) {
            const auto &set = Settings();
            const auto &ground = draft.tunGround;

            QStringList addresses{set.vpn_tun_ipv4_cidr};
            if (set.vpn_ipv6) addresses.append(set.vpn_tun_ipv6_cidr);

            QStringList always;
            QStringList ranges;
            QJsonArray sets;
            if (!set.disable_private_range_bypass) {
                always = {u"127.0.0.0/8"_s, u"255.255.255.255/32"_s};
                if (!ground.privateRangesAsSet) ranges = ground.privateRanges;
            }
            if (ground.privateRangesAsSet) sets.append(Tag::PrivateRangesSet);
            // The kill switch lets out only what passes Tun or the core, so with it everything enters.
            if (set.enable_tun_routing && !set.kill_switch) {
                ranges.append(directRanges(ground.directRanges));
                AppendAll(sets, ground.directSets);
            }
            if (draft.os == Darwin) {
                // The system's DNS address is in the range of Tun, and must not be left out along with it.
                for (const auto &own: std::as_const(addresses)) ranges = withoutRange(ranges, own);
            }
            // A strict route without IPv6 would refuse the computer's connections to itself as well.
            if (draft.os == Linux && set.vpn_strict_route && !set.vpn_ipv6) ranges.append(u"::1/128"_s);

            QJsonObject inbound{{"type"_L1, u"tun"_s},
                                {"tag"_L1, Tag::TunIn},
                                {"interface_name"_L1, draft.os == Darwin ? u""_s : u"fenosa-tun"_s}, // macOS names it itself
                                {"address"_L1, QJsonArray::fromStringList(addresses)},
                                {"mtu"_L1, set.vpn_mtu},
                                {"auto_route"_L1, true},
                                {"strict_route"_L1, set.vpn_strict_route},
                                {"route_exclude_address"_L1, QJsonArray::fromStringList(always + ranges)}};
            if (draft.os == Linux && set.vpn_auto_redirect) inbound.insert("auto_redirect"_L1, true);
            if (!sets.isEmpty()) inbound.insert("route_exclude_address_set"_L1, sets);
            setUdpIdleTime(inbound);
            return inbound;
        }
    } // namespace

    void WriteInbounds(Draft &draft) {
        if (!draft.isRun()) return;
        const auto &set = Settings();
        QJsonArray inbounds;
        if (draft.isServingSystemDns()) {
            inbounds.append(QJsonObject{{"type"_L1, u"direct"_s},
                                        {"tag"_L1, Tag::DnsSystem},
                                        {"listen"_L1, u"127.0.0.53"_s},
                                        {"listen_port"_L1, 53},
                                        {"reuse_addr"_L1, true}});
        }
        inbounds.append(QJsonObject{{"type"_L1, u"direct"_s},
                                    {"tag"_L1, Tag::DnsIn},
                                    {"listen"_L1, set.core_dns_in_lan ? u"::"_s : u"127.0.0.1"_s},
                                    {"listen_port"_L1, set.core_dns_in_port}});
        if (!set.disable_mixed_inbound) inbounds.append(localProxy());
        if (draft.isTun) {
            inbounds.append(tunInbound(draft));
            draft.result->tunIPv4CIDR = set.vpn_tun_ipv4_cidr;
        }
        AppendAll(inbounds, QString2QJsonObject(set.custom_inbound).value("inbounds"_L1).toArray());
        draft.result->coreConfig.insert("inbounds"_L1, inbounds);
    }
} // namespace Configs::Building
