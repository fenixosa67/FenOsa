// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/build/Survey.h"

#include <QFileInfo>
#include <QObject>
#include <QSet>

#include "include/base/Compatibility.h"
#include "include/base/UserLog.h"
#include "include/configs/RuleSetMirror.h"
#include "include/configs/build/Literals.h"
#include "include/configs/build/Lookup.h"
#include "include/configs/build/Tags.h"
#include "include/configs/build/WarpExit.h"
#include "include/configs/common/Protocols.h"
#include "include/configs/generate.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/entities/RuleTypes.h"
#include "include/routing/PersonalRules.h"
#include "include/routing/ServerRules.h"
#include "include/validation/ValidationText.h"
#ifdef Q_OS_LINUX
#include "include/sys/linux/systemChecks.h"
#endif

namespace Configs::Building {
    using namespace Qt::StringLiterals;

    namespace {
        // The routing set writes its sites and addresses as "suffix:example.com".
        QJsonArray valuesOf(const QStringList &items, QLatin1String kind) {
            QJsonArray values;
            for (const auto &item: items) {
                const auto text = QStringView(item).trimmed();
                if (!text.startsWith(kind)) continue;
                if (const auto value = text.sliced(kind.size()).trimmed(); !value.isEmpty()) values.append(value.toString());
            }
            return values;
        }

        Selectors selectorsOf(const QStringList &sites) {
            return {.ruleSets = valuesOf(sites, "ruleset:"_L1),
                    .domains = valuesOf(sites, "domain:"_L1),
                    .suffixes = valuesOf(sites, "suffix:"_L1),
                    .keywords = valuesOf(sites, "keyword:"_L1),
                    .regexes = valuesOf(sites, "regex:"_L1)};
        }

        bool doRangesMeet(const QString &one, const QString &other) {
            const auto a = QHostAddress::parseSubnet(one);
            const auto b = QHostAddress::parseSubnet(other);
            return IsRangeInside(a, b) || IsRangeInside(b, a);
        }

        // Such a server cannot be one of several in a configuration.
        bool isAlone(const ProfilePtr &profile) {
            return profile->outbound->traits().isProgram || IsWholeConfig(profile) || IsWholeXrayConfig(profile);
        }

        bool isVpn(const ProfilePtr &profile) { return Protocols::Is(profile->type, Protocols::VpnEndpoint); }

        // The servers a group puts before and after each of its own.
        QList<int> proxiesOfGroup(int groupId) {
            const auto group = dataManager->groupsRepo->GetGroup(groupId);
            if (group == nullptr) return {};
            QList<int> ids;
            for (const int id: {group->front_proxy_id, group->landing_proxy_id}) {
                if (id >= 0) ids.append(id);
            }
            return ids;
        }

        // The same for all members of a selector, whatever groups they come from.
        QList<int> proxiesOfMembers(const QList<int> &members) {
            QSet<int> groups;
            QList<int> ids;
            for (const int member: members) {
                const auto profile = FindProfile(member);
                if (profile == nullptr || groups.contains(profile->gid)) continue;
                groups.insert(profile->gid);
                for (const int id: proxiesOfGroup(profile->gid)) {
                    if (!ids.contains(id)) ids.append(id);
                }
            }
            return ids;
        }

        bool isAnyOnXray(const QList<int> &ids) {
            return std::ranges::any_of(ids, [](int id) {
                const auto profile = FindProfile(id);
                return profile != nullptr && RunsOnXray(profile);
            });
        }

        class Surveyor {
        public:
            explicit Surveyor(Draft &draft) : draft_(draft), ground_(draft.routeGround) {}

            QString run() {
                draft_.isTun = Settings().spmode_vpn;
                draft_.os = getOS();
#ifdef Q_OS_LINUX
                draft_.isSystemdResolved = isSystemdResolvedDefaultResolver();
#endif
                draft_.dns = RouteDns::OfRoute(draft_.routeId, &draft_.isDnsOfRoute);
                route_ = Routing::ForServer(dataManager->routesRepo->GetRouteProfile(draft_.routeId), draft_.server->id);
                if (route_ == nullptr) {
                    return QObject::tr("The chosen set of routing rules no longer exists. Choose another one in the settings.");
                }
                // A route that is to be used word for word gets nothing of ours.
                isVerbatim_ = route_->isRaw && route_->preventModifications;
                draft_.hasLayerThreeBridge = !isVerbatim_ && isLayerThreeBridgeOn();
                ground_.adblock = !isVerbatim_ && Settings().adblock_enable;

                if (auto error = ExitProblem(); !error.isEmpty()) return error;
                if (auto error = findWaysOut(); !error.isEmpty()) return error;
                if (auto error = findAuxiliaries(); !error.isEmpty()) return error;
                if (auto error = findRuleSets(); !error.isEmpty()) return error;
                readDns();
                readTun();
                return readExtraCore();
            }

        private:
            [[nodiscard]] bool isLayerThreeBridgeOn() const {
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_ARM)
                return false; // the core has no such bridge there and would refuse to start
#else
                return draft_.isTun && draft_.isRun() && Settings().vpn_l3_bridge;
#endif
            }

            // Xray looks names up by itself, and DNS has to be ready for that before the first connection.
            void noteXray(bool isUsed) { draft_.isProxyOnXray = draft_.isProxyOnXray || isUsed; }

            [[nodiscard]] bool isSelectorOnXray(const ProfilePtr &selector) const {
                const auto members = draft_.planOf(selector).build;
                return isAnyOnXray(members) || isAnyOnXray(proxiesOfMembers(members));
            }

            [[nodiscard]] bool isServerOnXray(const ProfilePtr &server) const {
                if (server->type == "autoselector"_L1) return isSelectorOnXray(server);
                if (server->type != "chain"_L1) return RunsOnXray(server);
                const auto *chain = server->Chain();
                return chain != nullptr && std::ranges::any_of(chain->list, [this](int id) {
                           const auto hop = FindProfile(id);
                           if (hop == nullptr) return false;
                           return hop->type == "autoselector"_L1 ? isSelectorOnXray(hop) : RunsOnXray(hop);
                       });
            }

            // ---- servers that rules send traffic to

            QString findWaysOut() {
                auto &tags = ground_.tagOf;
                tags[proxyID] = Tag::Proxy;
                tags[directID] = Tag::Direct;
                tags[warpBypassID] = CurrentExit() != ExitThrough::Server ? Tag::WarpBypass : Tag::Proxy;
                noteXray(isServerOnXray(draft_.server));

                int number = 0;
                for (const int id: route_->get_used_outbounds()) {
                    if (id < 0 || tags.contains(id)) continue;
                    const auto profile = FindProfile(id);
                    if (profile == nullptr) {
                        return QObject::tr("A routing rule sends traffic to a server that no longer exists.");
                    }
                    QList<int> hops;
                    if (auto error = hopsOfWayOut(profile, hops); !error.isEmpty()) return error;
                    if (auto error = addGroupProxies(profile, hops); !error.isEmpty()) return error;
                    tags[id] = Tag::hop(Tag::RouteChain, number);
                    ground_.waysOut.append({.hopIDs = hops, .chain = profile->type == "chain"_L1 ? profile : nullptr, .profile = profile});
                    number += static_cast<int>(hops.size());
                }
                return {};
            }

            QString hopsOfWayOut(const ProfilePtr &profile, QList<int> &hops) {
                if (profile->outbound->traits().isProgram || IsWholeConfig(profile)) {
                    return QObject::tr("A routing rule cannot lead to a server that runs a separate program or has a full configuration of its own.");
                }
                if (profile->type == "autoselector"_L1) {
                    return ValidationText::tr("Autoselector profiles cannot be used as route rule outbound. They are inherently too heavy to be used as auxiliary outbounds.");
                }
                hops = HopsOf(profile->id);
                if (profile->type != "chain"_L1) {
                    noteXray(RunsOnXray(profile));
                    return {};
                }
                if (hops.isEmpty()) return QObject::tr("A routing rule leads to an empty or damaged chain.");
                // In the order of the chain editor, so that the first bad hop there is the one reported.
                for (auto id = hops.crbegin(); id != hops.crend(); ++id) {
                    const auto hop = FindProfile(*id);
                    if (hop == nullptr) return QObject::tr("A routing rule leads to a chain with a server that no longer exists.");
                    if (isAlone(hop) || hop->type == "chain"_L1) {
                        return QObject::tr("A routing rule cannot lead to a chain with another chain, a separate program or a full configuration in it.");
                    }
                    if (hop->type == "autoselector"_L1) {
                        return QObject::tr("The routing profile sends traffic to %1, which holds an auto selector; such a chain can only be started, not used in routing rules")
                            .arg(profile->outbound->titleWithType());
                    }
                    noteXray(RunsOnXray(hop));
                }
                return {};
            }

            // The way out passes the proxies of its own group, as it does when it is started itself.
            QString addGroupProxies(const ProfilePtr &profile, QList<int> &hops) {
                const auto group = dataManager->groupsRepo->GetGroup(profile->gid);
                if (group == nullptr) return {};
                const int landing = group->landing_proxy_id;
                const int front = group->front_proxy_id;
                if (IsWholeXrayConfig(profile) && (front >= 0 || landing >= 0)) {
                    return ValidationText::tr("An Xray full config used in a routing rule cannot have a group front or landing proxy.");
                }
                for (const int id: {landing, front}) {
                    const auto proxy = id >= 0 ? FindProfile(id) : nullptr;
                    if (proxy == nullptr) continue; // the chain names the missing one
                    if (isAlone(proxy)) {
                        return QObject::tr("Group \"%1\" has a front or landing proxy that uses an extra core or is a full config, so its profiles cannot be routing rule outbounds").arg(group->name);
                    }
                    noteXray(RunsOnXray(proxy));
                }
                if (landing >= 0) hops.prepend(landing);
                if (front >= 0) hops.append(front);
                return {};
            }

            // ---- VPN tunnels that run next to the server

            // An endpoint exists once, so nothing that is part of one tunnel can be part of another.
            [[nodiscard]] QSet<int> serversInUse() const {
                QSet<int> used;
                const auto add = [&used](const QList<int> &ids) { used.unite(QSet<int>(ids.cbegin(), ids.cend())); };
                for (const auto &way: std::as_const(ground_.waysOut)) add(way.hopIDs);
                add(HopsOf(draft_.server->id));
                add(proxiesOfGroup(draft_.server->gid));
                const auto selector = draft_.server->type == "autoselector"_L1 ? draft_.server : SelectorInChain(draft_.server);
                if (selector != nullptr) add(proxiesOfMembers(draft_.planOf(selector).build));
                return used;
            }

            QString findAuxiliaries() {
                if (route_->endpointProfileIDs.isEmpty()) return {};
                auto used = serversInUse();
                int number = 0;
                for (const int id: std::as_const(route_->endpointProfileIDs)) {
                    const auto profile = FindProfile(id);
                    if (profile == nullptr) {
                        return QObject::tr("The routing profile lists an endpoint profile (id %1) that no longer exists").arg(id);
                    }
                    const auto hops = HopsOf(id);
                    if (auto error = auxiliaryProblem(*profile, hops, used); !error.isEmpty()) return error;
                    if (used.contains(id)) {
                        return QObject::tr("%1 is listed twice in the endpoints of the routing profile").arg(profile->outbound->titleWithType());
                    }
                    used.insert(id);
                    used.unite(QSet<int>(hops.cbegin(), hops.cend()));

                    RouteGround::Auxiliary auxiliary{.hopIDs = hops, .endpoint = profile};
                    ground_.tagOf[id] = Tag::hop(Tag::AuxEndpoint, number);
                    if (route_->innerHopEndpointIDs.contains(id)) {
                        for (int place = 1; place < hops.size(); ++place) {
                            // Rules can only ask a tunnel for the routes its server has announced.
                            if (!isVpn(FindProfile(hops.at(place)))) continue;
                            auxiliary.innerHops.append(place);
                            ground_.tagOf[hops.at(place)] = Tag::hop(Tag::AuxEndpoint, number + place);
                        }
                    }
                    ground_.auxiliaries.append(auxiliary);
                    number += static_cast<int>(hops.size());
                }
                if (route_->isRaw) return {};
                for (const auto &rule: std::as_const(route_->Rules)) {
                    if (rule->disabled || rule->type != endpointPreferredBy) continue;
                    if (const auto tag = ground_.tagOf.find(rule->outboundID); tag != ground_.tagOf.end()) {
                        ground_.endpointOrder.append(tag->second);
                    }
                }
                return {};
            }

            static QString auxiliaryProblem(const Profile &endpoint, const QList<int> &hops, const QSet<int> &used) {
                const auto name = endpoint.outbound->titleWithType();
                if (hops.isEmpty()) {
                    return QObject::tr("%1 is listed as a routing profile endpoint but is empty or corrupted").arg(name);
                }
                const auto exit = FindProfile(hops.first());
                if (exit != nullptr && !isVpn(exit)) {
                    return QObject::tr("%1 is listed as a routing profile endpoint, so its last hop must be an OpenVPN, OpenConnect or IKEv2 profile").arg(name);
                }
                for (const int id: hops) {
                    const auto hop = FindProfile(id);
                    if (hop == nullptr) {
                        return QObject::tr("%1 is listed as a routing profile endpoint but a hop of it no longer exists").arg(name);
                    }
                    if (isAlone(hop) || hop->type == "chain"_L1) {
                        return QObject::tr("Hops of the routing profile endpoint %1 cannot use an extra core, a full config, or be a chain").arg(name);
                    }
                    if (RunsOnXray(hop)) {
                        return QObject::tr("Hops of the routing profile endpoint %1 cannot run on the Xray core").arg(name);
                    }
                    if (used.contains(id)) {
                        return QObject::tr("%1 is used as an endpoint of the routing profile and by the started profile at the same time, remove it from one of them")
                            .arg(hop->outbound->titleWithType());
                    }
                }
                return {};
            }

            // ---- rule sets, DNS, Tun

            QString findRuleSets() {
                auto &sets = ground_.ruleSets;
                for (qsizetype i = 0; i < route_->Rules.size(); ++i) {
                    const auto &rule = route_->Rules.at(i);
                    if (rule->disabled || rule->type == endpointPreferredBy) continue;
                    if (!route_->isRaw && FenosaRouting::isWantedSite(*rule)) {
                        for (const auto &site: std::as_const(rule->domain)) ground_.wantedSites << "full:"_L1 + site;
                        for (const auto &site: std::as_const(rule->domain_suffix)) ground_.wantedSites << "domain:"_L1 + site;
                        ground_.wantedAddresses << rule->ip_cidr;
                    }
                    for (const auto &item: std::as_const(rule->rule_set)) {
                        const auto name = item.trimmed();
                        if (name.isEmpty()) continue;
                        const auto tag = get_rule_set_name(name);
                        if (std::ranges::any_of(sets, [&](const auto &set) { return set.first == tag; })) continue;
                        if (is_rule_set_url(name)) {
                            sets.append({tag, name});
                            continue;
                        }
                        const bool isAdblock = name == Tag::AdblockSet || name == Fenosa::Compat::kOldAdblockRuleSet;
                        const auto address = isAdblock ? QString(adblockRuleSetUrl) : rule_set_list_url(name);
                        if (!address.isEmpty()) {
                            sets.append({tag, OnMirror(address)});
                        } else if (!route_->isRaw) { // a raw route does not use its rules, they are an old copy
                            return QStringLiteral("Unknown rule-set \"%1\" in rule \"%2\" of routing profile \"%3\"").arg(name, route_->RuleLabel(i), route_->name);
                        }
                    }
                }
                return {};
            }

            void readDns() {
                if (!draft_.dns.enable_dns_routing) return;
                auto &ground = draft_.dnsGround;
                const auto direct = route_->get_direct_sites();
                ground.hasDirectSites = !direct.isEmpty();
                ground.direct = selectorsOf(direct);
                const auto proxy = route_->get_proxy_sites();
                ground.hasProxySites = !proxy.isEmpty();
                ground.proxy = selectorsOf(proxy);
                for (const auto &one: route_->get_conditional_sites()) {
                    ground.conditional.append({.server = one.outboundID == directID ? Tag::DnsDirect : Tag::DnsRemote,
                                               .conditions = one.conditions,
                                               .selectors = selectorsOf(one.sites)});
                }
            }

            void readTun() {
                noteXray(isAnyOnXray(proxiesOfGroup(draft_.server->gid)));

                auto &ground = draft_.tunGround;
                const auto direct = route_->get_direct_ips();
                ground.directSets = valuesOf(direct, "ruleset:"_L1);
                ground.directRanges = valuesOf(direct, "ip:"_L1);
                const auto &set = Settings();
                if (set.disable_private_range_bypass) return;

                // What Tun leaves out never reaches the rules, so a range that a rule is about stays in.
                const auto wanted = route_->get_hijacked_ips();
                for (const auto &saved: set.vpn_private_ranges) {
                    if (saved.trimmed().isEmpty()) continue;
                    const auto range = AsPrefix(saved);
                    if (range.isEmpty()) {
                        if (draft_.isTun) {
                            LogForUser(QObject::tr("Skipped the Tun private range \"%1\": it is not a valid IP address or CIDR.").arg(saved.trimmed()));
                        }
                        continue;
                    }
                    if (std::ranges::none_of(wanted, [&](const QString &one) { return doRangesMeet(range, one); })) {
                        ground.privateRanges.append(range);
                    }
                }
                // With auto_redirect on Linux, DNS to an address left out by a plain list would pass by us
                // as well; one left out by a rule set is still caught.
                ground.privateRangesAsSet = draft_.isTun && draft_.os == Linux && set.vpn_auto_redirect &&
                                            !ground.privateRanges.isEmpty() && !isVerbatim_;
            }

            QString readExtraCore() {
                const auto profile = ExtraCoreOf(draft_.server);
                if (profile == nullptr) return {};
                const auto *program = profile->ExtraCore();
                if (program == nullptr) return "failed to cast to extracore, type is: "_L1 + profile->type;
                auto &data = *draft_.result->extraCoreData;
                data.path = QFileInfo(program->extraCorePath).canonicalFilePath();
                data.args = program->extraCoreArgs;
                data.config = program->extraCoreConf;
                data.noLog = program->noLogs;
                return {};
            }

            Draft &draft_;
            RouteGround &ground_;
            std::shared_ptr<RouteProfile> route_;
            bool isVerbatim_ = false;
        };
    } // namespace

    QString Survey(Draft &draft) { return Surveyor(draft).run(); }

    AutoSelectorPlan Draft::planOf(const ProfilePtr &selector) const {
        const auto known = plans_.constFind(selector->id);
        return known != plans_.cend() ? *known : *plans_.insert(selector->id, PlanAutoSelector(selector));
    }
} // namespace Configs::Building

namespace Configs {
    using namespace Qt::StringLiterals;

    bool CanBeAuxEndpoint(const std::shared_ptr<Profile> &profile) {
        if (profile == nullptr) return false;
        if (profile->type != "chain"_L1) return Building::isVpn(profile);
        const auto hops = Building::HopsOf(profile->id);
        const auto exit = hops.isEmpty() ? nullptr : Building::FindProfile(hops.first());
        return exit != nullptr && Building::isVpn(exit);
    }

    QList<int> AuxEndpointInnerHops(int endpointProfileID) {
        const auto profile = Building::FindProfile(endpointProfileID);
        if (profile == nullptr || profile->type != "chain"_L1 || !CanBeAuxEndpoint(profile)) return {};
        QList<int> inner;
        for (const int id: Building::HopsOf(endpointProfileID).sliced(1)) {
            if (const auto hop = Building::FindProfile(id); hop != nullptr && Building::isVpn(hop)) inner.append(id);
        }
        return inner;
    }
} // namespace Configs
