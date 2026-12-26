// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/build/Chain.h"

#include <QObject>

#include "include/base/Json.h"
#include "include/base/Net.h"
#include "include/base/Text.h"
#include "include/configs/DnsAddress.h"
#include "include/configs/build/Dns.h"
#include "include/configs/build/Lookup.h"
#include "include/configs/build/Tags.h"
#include "include/configs/build/WarpExit.h"
#include "include/configs/build/XrayConfig.h"
#include "include/configs/common/Protocols.h"
#include "include/configs/common/utils.h"
#include "include/configs/common/xrayStreamSetting.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"

namespace Configs::Building {
    using namespace Qt::StringLiterals;

    namespace {
        // The hops, sorted by the core that runs them: sing-box, then Xray, then sing-box again.
        struct Hops {
            QList<ProfilePtr> all;
            QList<ProfilePtr> front;
            QList<ProfilePtr> xray;
            QList<ProfilePtr> back;
            bool isEnteringXray = false;
            bool isLeavingXray = false;
            QString error;
        };

        bool isOnXray(const ProfilePtr &hop) { return hop->outbound->traits().isOnXray; }

        // What cannot be put into a chain. The texts are English, like all errors of the build that
        // only a wrong setup can cause.
        QString chainProblem(const QList<ProfilePtr> &hops, int coreChanges) {
            qsizetype programs = 0;
            qsizetype wholeXray = 0;
            for (const auto &hop: hops) {
                if (IsWholeConfig(hop)) {
                    return QObject::tr("A server with a full configuration of its own cannot be a part of a chain.");
                }
                if (hop->outbound->traits().isProgram) ++programs;
                if (hop->outbound->traits().isWholeXrayConfig) ++wholeXray;
            }
            if (programs > 1) return QObject::tr("A chain can hold only one server that runs a separate program.");
            if (wholeXray > 1) return QObject::tr("A chain can hold only one full Xray configuration.");
            if (programs > 0 && wholeXray > 0) {
                return u"Extra-core and custom Xray full config profiles cannot be combined in a chain"_s;
            }
            if (wholeXray > 0 && std::ranges::any_of(hops, isOnXray)) {
                return QObject::tr("A full Xray configuration cannot share a chain with other servers that run on Xray.");
            }
            // Both are programs of their own that sing-box hands traffic to; what they do with it later
            // is out of its reach.
            if (programs == 1 && !hops.last()->outbound->traits().isProgram) {
                return u"Extra-core profiles can only be the final hop in a chain (top of the chain editor)"_s;
            }
            if (wholeXray == 1 && !hops.last()->outbound->traits().isWholeXrayConfig) {
                return QObject::tr("A full Xray configuration can only be the last server of a chain.");
            }
            if (coreChanges > 2) {
                return QObject::tr("The servers of a chain that run on Xray have to stand next to each other.");
            }
            return {};
        }

        Hops lookUp(const Draft &draft, const QList<int> &ids) {
            Hops hops;
            int coreChanges = 0;
            bool isInXray = false;
            for (const int id: ids) {
                const bool isExit = id == warpProfileID;
                const auto hop = isExit ? ExitProfile(&hops.error) : FindProfile(id);
                if (hop == nullptr) {
                    if (!isExit) hops.error = MissingHopProblem(draft, id);
                    return hops;
                }
                if (hop->type == "chain"_L1) {
                    hops.error = QObject::tr("A chain cannot be a part of another chain.");
                    return hops;
                }
                if (hop->type == "autoselector"_L1) {
                    // It picks another server from time to time, and a chain wants the same one always.
                    hops.error = QObject::tr("An automatic choice of a server cannot be a part of this chain.");
                    return hops;
                }
                if (isOnXray(hop) != isInXray) {
                    isInXray = !isInXray;
                    (isInXray ? hops.isEnteringXray : hops.isLeavingXray) = true;
                    ++coreChanges;
                }
                hops.all.append(hop);
                (isInXray ? hops.xray : hops.xray.isEmpty() ? hops.front : hops.back).append(hop);
            }
            hops.error = chainProblem(hops.all, coreChanges);
            return hops;
        }

        // The address the hop's ECH keys are asked from; empty when the hop has its keys, or the address
        // is of no use.
        QString echResolverOf(const Profile &hop) {
            const auto *tls = hop.outbound->parts().tls;
            if (tls == nullptr || !tls->enabled) return {};
            const auto &ech = tls->ech;
            if (!ech.enabled || !ech.config.isEmpty() || !ech.config_path.isEmpty()) return {};
            const auto resolver = ech.resolver.trimmed();
            DnsAddress address;
            return ParseDnsAddress(resolver, &address) && address.type != "dhcp"_L1 ? resolver : QString();
        }

        // Tunnels made of DNS queries: their own sites have to be asked directly.
        void collectDnsTunnels(HopNeeds &needs, const Profile &hop) {
            QStringList sites;
            if (const auto *dnstt = hop.Dnstt()) sites.append(dnstt->domain);
            if (const auto *master = hop.MasterDns()) sites.append(master->domains);
            for (const auto &site: std::as_const(sites)) {
                // The core compares with the question in small letters.
                auto name = toAceHost(site.trimmed()).toLower();
                if (name.endsWith(u'.')) name.chop(1);
                if (!name.isEmpty() && !needs.dnsTunnelDomains.contains(name)) needs.dnsTunnelDomains.append(name);
            }
        }

        // Settings that the three VPN protocols share.
        struct VpnTraits {
            QString dns;
            bool isGated = false; // takes only the traffic that the server has announced routes for

            explicit VpnTraits(const Profile &hop) {
                const auto take = [this](const auto *server) {
                    if (server == nullptr) return;
                    dns = server->tunnel_dns;
                    isGated = server->only_advertised_routes;
                };
                take(hop.IKEv2());
                take(hop.OpenConnect());
                take(hop.OpenVPN());
            }
        };

        class ChainBuilder {
        public:
            ChainBuilder(const Draft &draft, const ChainRequest &request)
                : draft_(draft), request_(request), hops_(lookUp(draft, request.hopIDs)) {}

            ChainOutput build() {
                out_.entryTag = request_.isMain ? Tag::Proxy : tagAt(0);
                out_.error = hops_.error;
                if (out_.error.isEmpty()) out_.error = buildParts();
                return std::move(out_);
            }

        private:
            // One part of the chain that sing-box runs.
            struct SingPart {
                QList<ProfilePtr> hops;
                int firstNumber = 0;
                bool isFirst = false;
                bool isLast = false;
                std::optional<BridgeEndpoint> intoXray; // the hop after them
            };

            [[nodiscard]] QString tagAt(int place) const { return Tag::hop(request_.prefix, request_.firstNumber + place); }

            QString buildParts() {
                if (!hops_.all.isEmpty() && IsWholeXrayConfig(hops_.all.last())) {
                    if (auto error = takeWholeXray(*hops_.all.last()); !error.isEmpty()) return error;
                }

                // Xray cannot use an outbound of sing-box, so when it ends the chain, the way through
                // that outbound leads over a bridge as well.
                const bool isXrayLast = !hops_.xray.isEmpty() && hops_.back.isEmpty();
                const bool isXrayThrough = isXrayLast && !request_.through.isEmpty();
                const bool isLeavingXray = hops_.isLeavingXray || isXrayThrough;

                std::optional<BridgeEndpoint> intoXray, outOfXray;
                if (hops_.isEnteringXray) {
                    intoXray = openBridge(request_.ports.intoXray);
                    if (!intoXray) return QObject::tr("No free local port was found to join the two cores.");
                    out_.bridges.append({Bridge::Kind::SingToXray, *intoXray, out_.entryTag});
                }
                const int backNumber = static_cast<int>(hops_.front.size()) + (intoXray ? 1 : 0);
                if (isLeavingXray) {
                    outOfXray = openBridge(request_.ports.outOfXray);
                    if (!outOfXray) return QObject::tr("No free local port was found to join the two cores.");
                    out_.bridges.append({Bridge::Kind::XrayToSing, *outOfXray, isXrayThrough ? request_.through : tagAt(backNumber)});
                }

                auto error = buildSing({.hops = hops_.front, .isFirst = true, .isLast = hops_.xray.isEmpty(), .intoXray = intoXray});
                if (error.isEmpty()) error = buildXray(outOfXray);
                if (error.isEmpty()) error = buildSing({.hops = hops_.back, .firstNumber = backNumber, .isLast = true});
                if (!error.isEmpty()) return error;

                if (!hops_.all.isEmpty()) {
                    TrafficChainGroup group;
                    for (const auto &hop: std::as_const(hops_.all)) group.profiles.append(OriginalOf(hop));
                    // What passes the back part has passed the others too, and it is not counted twice.
                    group.watchTag = hops_.back.isEmpty() ? out_.entryTag : tagAt(backNumber);
                    out_.traffic = group;
                }
                return {};
            }

            std::optional<BridgeEndpoint> openBridge(int foundPort) {
                if (foundPort <= 0) {
                    // Both at once, so that they cannot get the same one.
                    if (freePorts_.isEmpty()) freePorts_ = MkManyPorts(2);
                    foundPort = freePorts_.takeFirst();
                }
                if (foundPort <= 0) return std::nullopt;
                return BridgeEndpoint{.port = foundPort, .password = GetRandomString(32)};
            }

            QString takeWholeXray(const Profile &hop) {
                const auto *custom = hop.Custom();
                if (custom == nullptr) return QObject::tr("The saved data of this server is damaged.");
                auto config = QString2QJsonObject(custom->config);
                if (config.isEmpty()) return QObject::tr("The full Xray configuration is not valid JSON.");
                UpgradeXrayConfig(config);

                BridgeEndpoint bridge{.port = request_.ports.intoWholeXray};
                if (bridge.port <= 0) bridge.port = MkManyPorts(1, bridge.host).first();
                if (bridge.port <= 0) return QObject::tr("No free local port was found to join the two cores.");
                bridge.password = GetRandomString(32);
                out_.bridges.append({Bridge::Kind::XrayWholeConfig, bridge, {}});
                intoWholeXray_ = bridge;

                auto listener = bridge.xrayInbound(Tag::XrayFullConfigIn);
                listener.insert("sniffing"_L1, QJsonObject{{"enabled"_L1, Settings().traffic_sniffing},
                                                           {"destOverride"_L1, QJsonArray{u"http"_s, u"tls"_s, u"quic"_s}},
                                                           {"routeOnly"_L1, false}});
                // Our listener stands in for the one that programs would use, so that the rules of the
                // configuration treat its traffic the same way.
                auto inbounds = config.value("inbounds"_L1).toArray();
                const auto replaced = XrayClientListenerIndex(inbounds);
                if (replaced >= 0) {
                    TakeOverXrayListener(listener, inbounds.at(replaced).toObject());
                    inbounds.removeAt(replaced);
                }
                if (request_.isXrayBesideOthers) {
                    // Only what two instances cannot both have.
                    static const QSet<QString> single = {u"inbounds"_s, u"api"_s, u"metrics"_s, u"reverse"_s, u"env"_s, u"geodata"_s};
                    for (const auto &key: config.keys()) {
                        if (single.contains(key.toLower())) config.remove(key);
                    }
                }
                if (request_.isXrayBesideOthers || !draft_.isRun()) inbounds = {};
                inbounds.prepend(listener);
                config.insert("inbounds"_L1, inbounds);
                SetXrayIdleTime(config);

                if (Settings().xray_use_system_ca) {
                    auto outbounds = config.value("outbounds"_L1).toArray();
                    for (auto &&item: outbounds) {
                        if (!item.isObject()) continue;
                        auto outbound = item.toObject();
                        UseXraySystemCA(outbound);
                        item = outbound;
                    }
                    config.insert("outbounds"_L1, outbounds);
                }
                out_.wholeXray = config;
                return {};
            }

            // The key under which a hop looks up the name of its server; empty leaves it to the core.
            QJsonObject resolverFor(const Profile &hop, bool isNextAskingDns) {
                // With an own DNS section there are no servers of ours to refer to.
                if (const auto ech = HasOwnDnsObject(draft_) ? QString() : echResolverOf(hop); !ech.isEmpty()) {
                    const auto tag = EchResolverTag(ech);
                    out_.needs.echResolvers.insert(tag, ech);
                    auto resolver = DirectResolver();
                    resolver.insert("server"_L1, tag);
                    return resolver;
                }
                // A realm looks for its STUN servers with this key only.
                if (const auto *hysteria = hop.Hysteria(); hysteria != nullptr && hysteria->RealmActive()) {
                    return {{"server"_L1, Tag::DnsDirect}};
                }
                // The name of this server is passed on as it is, and the next hop would ask for it
                // through the very connection that is being made.
                if (isNextAskingDns && !hop.outbound->traits().isEndpoint) return DirectResolver();
                return {};
            }

            void noteVpn(const Profile &hop, const QString &tag, bool isAuxiliary) {
                out_.vpnEndpointProfiles.insert(tag, hop.id);
                const VpnTraits vpn(hop);
                if (vpn.dns != kTunnelDnsNone) out_.needs.vpnEndpoints.insert(tag, hop.type);
                // An auxiliary tunnel answers only for the names it announces.
                if (vpn.dns == kTunnelDnsStrict && (tag == Tag::Proxy || tag == Tag::WarpBypass)) out_.needs.strictVpn = tag;
                if (vpn.isGated && !isAuxiliary) out_.needs.vpnGates.append(tag);
            }

            QString buildSing(const SingPart &part) {
                const auto count = part.hops.size();
                const auto total = count + (part.intoXray ? 1 : 0);
                const auto isWarpInFront = part.isFirst && request_.isWarpInFront;
                const auto tagOf = [&](qsizetype i) {
                    if (part.isFirst && request_.isMain && i == 0) return Tag::Proxy;
                    if (isWarpInFront && i == 1) return Tag::WarpBypass;
                    return tagAt(part.firstNumber + static_cast<int>(i));
                };
                for (qsizetype i = 0; i < total; ++i) {
                    const auto hop = i < count ? part.hops.at(i) : nullptr; // null is the bridge into Xray
                    const auto tag = tagOf(i);
                    // Rules can name where the chain begins, and the server behind the WARP exit.
                    const bool isNamed = i == 0 || (isWarpInFront && i == 1) || (part.isFirst && request_.namedTags.contains(tag));
                    if (hop != nullptr && isNamed && Protocols::Is(hop->type, Protocols::VpnEndpoint)) {
                        noteVpn(*hop, tag, part.isFirst && request_.isAuxiliary);
                    }

                    QJsonObject object;
                    if (hop == nullptr) {
                        object = part.intoXray->singOutbound();
                    } else if (intoWholeXray_ && IsWholeXrayConfig(hop)) {
                        object = intoWholeXray_->singOutbound();
                    } else {
                        const auto built = hop->outbound->build();
                        if (!built.error.isEmpty()) return built.error;
                        object = built.object;
                    }
                    object.insert("tag"_L1, tag);
                    if (hop != nullptr) collectDnsTunnels(out_.needs, *hop);

                    // What the hop is reached through.
                    const bool isLastHop = i + 1 == total;
                    const auto next = i + 1 < count ? part.hops.at(i + 1) : nullptr;
                    bool isNextAskingDns = false;
                    if (!isLastHop && request_.isLinked) {
                        // The tag by number, even where the next hop has a name of its own.
                        object.insert("detour"_L1, tagAt(part.firstNumber + static_cast<int>(i) + 1));
                        isNextAskingDns = next != nullptr && AsksDnsRules(*next);
                    } else if (isLastHop && part.isLast && !request_.through.isEmpty()) {
                        object.insert("detour"_L1, request_.through);
                        isNextAskingDns = request_.isThroughAskingDns;
                    }
                    if (isWarpInFront && i == 0) object.insert("detour"_L1, Tag::WarpBypass);

                    if (hop != nullptr) {
                        const auto resolver = resolverFor(*hop, isNextAskingDns);
                        if (!resolver.isEmpty()) object.insert("domain_resolver"_L1, resolver);
                        if (const auto *tls = hop->outbound->parts().tls) tls->applyEngine(object);
                    }
                    (hop != nullptr && hop->outbound->traits().isEndpoint ? out_.endpoints : out_.outbounds).append(object);
                }
                return {};
            }

            QString buildXray(const std::optional<BridgeEndpoint> &outOfXray) {
                const auto count = hops_.xray.size();
                for (qsizetype i = 0; i < count; ++i) {
                    auto [object, error] = hops_.xray.at(i)->outbound->buildXray();
                    if (!error.isEmpty()) return error;
                    object.insert("tag"_L1, i == 0 ? out_.entryTag : tagAt(static_cast<int>(i)));
                    const bool hasNext = i + 1 < count || outOfXray;
                    if (hasNext && (request_.isLinked || outOfXray)) SetXrayDialerProxy(object, tagAt(static_cast<int>(i) + 1));
                    if (Settings().xray_use_system_ca) UseXraySystemCA(object);
                    out_.xrayOutbounds.append(object);
                }
                if (outOfXray) out_.xrayOutbounds.append(outOfXray->xrayOutbound(tagAt(static_cast<int>(count))));
                return {};
            }

            const Draft &draft_;
            const ChainRequest &request_;
            const Hops hops_;
            std::optional<BridgeEndpoint> intoWholeXray_;
            QList<int> freePorts_;
            ChainOutput out_;
        };
    } // namespace

    HopSummary::HopSummary(const QList<int> &hopIDs, bool isThroughSing) {
        bool isInXray = false;
        const auto turn = [&](bool isXrayNext) {
            if (isXrayNext == isInXray) return;
            isInXray = isXrayNext;
            (isXrayNext ? isEnteringXray : isLeavingXray) = true;
            ++coreChanges;
        };
        for (const int id: hopIDs) {
            const auto hop = FindProfile(id);
            if (hop == nullptr) {
                isContinuable = false;
                continue;
            }
            if (hop->outbound->traits().isWholeXrayConfig) isEndingInWholeXray = true;
            if (hop->outbound->traits().isWholeXrayConfig || hop->outbound->traits().isProgram) isContinuable = false;
            turn(isOnXray(hop));
        }
        if (isThroughSing) turn(false);
    }

    ChainPorts HopSummary::takePorts(QList<int> &found) const {
        ChainPorts ports;
        if (isEnteringXray) ports.intoXray = found.takeFirst();
        if (isLeavingXray) ports.outOfXray = found.takeFirst();
        if (isEndingInWholeXray) ports.intoWholeXray = found.takeFirst();
        return ports;
    }

    void HopNeeds::merge(const HopNeeds &later) {
        echResolvers.insert(later.echResolvers);
        for (const auto &site: later.dnsTunnelDomains) {
            if (!dnsTunnelDomains.contains(site)) dnsTunnelDomains.append(site);
        }
        vpnEndpoints.insert(later.vpnEndpoints);
        if (!later.strictVpn.isEmpty()) strictVpn = later.strictVpn;
        vpnGates.append(later.vpnGates);
    }

    ChainOutput BuildChain(const Draft &draft, const ChainRequest &request) { return ChainBuilder(draft, request).build(); }

    void AddChain(Draft &draft, const ChainOutput &chain) {
        AppendAll(draft.outbounds, chain.outbounds);
        AppendAll(draft.endpoints, chain.endpoints);
        AppendAll(draft.xrayOutbounds, chain.xrayOutbounds);
        draft.bridges.add(chain.bridges);
        draft.needs.merge(chain.needs);
        // Tests write DNS first, before it is known which hops their chains have.
        if (draft.result->coreConfig.contains("dns"_L1)) AddEchServers(draft, chain.needs);
        draft.result->vpnEndpointProfiles.insert(chain.vpnEndpointProfiles);
    }

    QString MissingHopProblem(const Draft &draft, int id) {
        const auto number = QString::number(id);
        if (draft.server != nullptr && draft.server->type == "chain"_L1) {
            const auto *chain = draft.server->Chain();
            if (chain != nullptr && chain->list.contains(id)) {
                return QObject::tr("Chain \"%1\" has a hop (profile id %2) that no longer exists, edit the chain to remove it").arg(draft.server->name, number);
            }
        }
        auto groups = dataManager->groupsRepo->GetAllGroupIds();
        if (draft.server != nullptr) groups.prepend(draft.server->gid);
        for (const int groupId: std::as_const(groups)) {
            const auto group = dataManager->groupsRepo->GetGroup(groupId);
            if (group == nullptr) continue;
            if (group->front_proxy_id == id) return QObject::tr("Group \"%1\" has a front proxy that has been deleted.").arg(group->name);
            if (group->landing_proxy_id == id) return QObject::tr("Group \"%1\" has a landing proxy that has been deleted.").arg(group->name);
        }
        return QObject::tr("A proxy in the chain can no longer be found.");
    }

    bool AsksDnsRules(const Profile &hop) {
        if (hop.outbound->traits().isEndpoint) return true;
        // Plain SOCKS4 takes addresses only.
        const auto *socks = hop.Socks();
        return socks != nullptr && socks->version == 4 && !socks->socks4a;
    }

    void CollectEchResolver(HopNeeds &needs, const Profile &hop) {
        if (const auto resolver = echResolverOf(hop); !resolver.isEmpty()) needs.echResolvers.insert(EchResolverTag(resolver), resolver);
    }
} // namespace Configs::Building
