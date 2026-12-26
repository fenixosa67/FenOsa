// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/RouteProfile.h"

#include "include/base/Json.h"
#include "include/base/UserLog.h"
#include "include/configs/ConfigBuild.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/RawRoute.h"
#include "include/routing/PersonalRules.h"

#include <QObject>
#include <QSet>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        // Without no_drop the core stops answering after many rejects, and a page full of ads then waits for its connections to time out.
        QJsonObject adblockRule() {
            return {{"action", "reject"}, {"no_drop", true}, {"rule_set", QJsonArray{adblockRuleSetTag}}};
        }

        QStringList prefixed(QLatin1StringView prefix, const QStringList &values) {
            QStringList lines;
            for (const auto &value : values)
                if (const auto text = value.trimmed(); !text.isEmpty()) lines << prefix + text;
            return lines;
        }

        // Built-in lists of addresses and of sites are told apart by their names.
        QStringList ruleSetsNamed(QLatin1StringView start, const RouteRule &rule) {
            auto lines = prefixed("ruleset:"_L1, rule.rule_set);
            lines.removeIf([&start](const QString &line) { return !QStringView(line).sliced("ruleset:"_L1.size()).startsWith(start); });
            return lines;
        }

        QStringList sitesOf(const RouteRule &rule) {
            return ruleSetsNamed("geosite-"_L1, rule) + prefixed("domain:"_L1, rule.domain) + prefixed("suffix:"_L1, rule.domain_suffix) +
                   prefixed("keyword:"_L1, rule.domain_keyword) + prefixed("regex:"_L1, rule.domain_regex);
        }

        // DNS rules have these conditions too.
        QJsonObject networksOf(const RouteRule &rule) {
            QJsonObject conditions;
            if (const auto names = prefixed({}, rule.wifi_ssid); !names.isEmpty()) conditions["wifi_ssid"_L1] = QListStr2QJsonArray(names);
            if (const auto addresses = prefixed({}, rule.wifi_bssid); !addresses.isEmpty()) conditions["wifi_bssid"_L1] = QListStr2QJsonArray(addresses);
            return conditions;
        }

        // A DNS query does not tell the app, and an inverted rule lists what it does not take.
        bool holdsForSites(const RouteRule &rule, int outbound) {
            const auto apps = rule.process_name + rule.process_path + rule.process_path_regex + rule.package_name;
            return !rule.disabled && rule.action == "route"_L1 && rule.outboundID == outbound && !rule.invert && prefixed({}, apps).isEmpty();
        }

        template<typename Collect>
        QStringList fromEverywhere(const QList<std::shared_ptr<RouteRule>> &rules, int outbound, Collect &&collect) {
            QStringList found;
            for (const auto &rule : rules)
                if (holdsForSites(*rule, outbound) && networksOf(*rule).isEmpty()) found << collect(*rule);
            return found;
        }
    }

    RouteProfile::RouteProfile(const RouteProfile &other) :
        id(other.id), name(other.name), defaultOutboundID(other.defaultOutboundID),
        isRaw(other.isRaw), rawRoute(other.rawRoute), preventModifications(other.preventModifications),
        isRemote(other.isRemote), remoteURL(other.remoteURL), autoUpdate(other.autoUpdate), remoteLastUpdate(other.remoteLastUpdate), source_gid(other.source_gid), listFallback(other.listFallback),
        endpointProfileIDs(other.endpointProfileIDs), innerHopEndpointIDs(other.innerHopEndpointIDs),
        customDns(other.customDns), dns(other.dns) {
        Rules.reserve(other.Rules.size());
        for (const auto &rule : other.Rules) Rules << std::make_shared<RouteRule>(*rule);
    }

    std::shared_ptr<RouteProfile> RouteProfile::GetDefaultChain() {
        auto profile = std::make_shared<RouteProfile>();
        profile->name = u"Default"_s;
        profile->defaultOutboundID = proxyID;
        profile->listFallback = true;
        return profile;
    }

    bool RouteProfile::useAllWhenEmpty() const {
        if (defaultOutboundID != directID || isRaw || isRemote || preventModifications) return false;
        // The default and subscription profiles predate the explicit list preference.
        if (!listFallback && source_gid < 0 && name != u"Default"_s) return false;
        return std::none_of(Rules.cbegin(), Rules.cend(), [](const auto &rule) {
            if (rule->disabled || rule->outboundID != proxyID) return false;
            const auto field = FenosaRouting::ownedField(*rule);
            return !field.isEmpty() && !rule->get_current_value_string(field).isEmpty();
        });
    }

    QString RouteProfile::RuleLabel(qsizetype index) const {
        const auto &own = Rules.at(index)->name;
        return own.trimmed().isEmpty() ? u"#%1"_s.arg(index + 1) : own;
    }

    QJsonArray RouteProfile::get_route_rules(bool forView, const std::map<int, QString> &outboundMap, QList<int> *sourceIndexes) const {
        QJsonArray rules;
        QList<int> indexes;
        const auto add = [&](const QJsonObject &rule, qsizetype index) {
            rules << rule;
            indexes << static_cast<int>(index);
        };

        bool adblock = Settings().adblock_enable; // still to be added: after the rules that only prepare a connection, before any that sends it
        for (const auto i : FenosaRouting::workingOrder(Rules)) {
            const auto &rule = *Rules.at(i);
            if (rule.disabled || (rule.type != custom && rule.isEmpty())) continue;
            if (rule.build_skips()) {
                LogForUser(u"Skipping rule \"%1\" of routing profile \"%2\": it has no match conditions"_s.arg(RuleLabel(i), name));
                continue;
            }
            const auto tag = outboundMap.find(rule.outboundID);
            if (tag == outboundMap.end() && rule.type == endpointPreferredBy && !forView) {
                LogForUser(u"Skipping an endpoint rule whose endpoint is no longer in the routing profile"_s);
                continue;
            }
            const auto json = rule.get_rule_json(forView, tag == outboundMap.end() ? QString() : tag->second);
            if (json.isEmpty()) {
                LogForUser(u"Aborted generating routing section, an error has occurred"_s);
                if (sourceIndexes) sourceIndexes->clear();
                return {};
            }
            if (adblock && json["action"_L1] == "route"_L1) {
                add(adblockRule(), -1);
                adblock = false;
            }
            add(json, i);
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
            if (const auto anySpelling = FenosaRouting::withAnySpelling(json); !anySpelling.isEmpty()) add(anySpelling, i);
#endif
        }
        if (adblock) add(adblockRule(), -1);
        if (sourceIndexes) *sourceIndexes = indexes;
        return rules;
    }

    QList<int> RouteProfile::get_used_outbounds() const {
        if (isRaw) return RawOutbounds(QString2QJsonObject(rawRoute));
        QList<int> used;
        for (const auto &rule : Rules) {
            // Endpoints are built because the profile lists them, not because of their rules.
            if (rule->disabled || rule->type == endpointPreferredBy) continue;
            // With another action the outbound is only a leftover.
            if (const auto action = rule->effective_action(); action == "route"_L1 || action == "bypass"_L1) used << rule->outboundID;
        }
        return used;
    }

    QStringList RouteProfile::get_direct_sites() const {
        return fromEverywhere(Rules, directID, sitesOf);
    }

    QStringList RouteProfile::get_proxy_sites() const {
        return fromEverywhere(Rules, proxyID, sitesOf);
    }

    QStringList RouteProfile::get_direct_ips() const {
        return fromEverywhere(Rules, directID, [](const RouteRule &rule) { return ruleSetsNamed("geoip-"_L1, rule) + prefixed("ip:"_L1, rule.ip_cidr); });
    }

    QList<RouteProfile::ConditionalSites> RouteProfile::get_conditional_sites() const {
        QList<ConditionalSites> found;
        const auto addOwn = [&](bool isOwn(const RouteRule &)) {
            for (const auto &rule : Rules) {
                if (rule->disabled || !isOwn(*rule)) continue;
                if (const auto sites = sitesOf(*rule); !sites.isEmpty()) found << ConditionalSites{rule->outboundID, {}, sites};
            }
        };
        addOwn(FenosaRouting::isBypass);
        addOwn(FenosaRouting::isWantedSite);
        for (const auto &rule : Rules) {
            if (!holdsForSites(*rule, directID) && !holdsForSites(*rule, proxyID)) continue;
            const auto networks = networksOf(*rule);
            const auto sites = sitesOf(*rule);
            if (!networks.isEmpty() && !sites.isEmpty()) found << ConditionalSites{rule->outboundID, networks, sites};
        }
        return found;
    }

    QStringList RouteProfile::get_hijacked_ips() const {
        QStringList found;
        for (const auto &rule : Rules) {
            const bool sent = rule->action == "route"_L1 && rule->outboundID != directID;
            if (rule->disabled || (!sent && rule->action != "reject"_L1)) continue;
            if (rule->ip_is_private) found << Settings().vpn_private_ranges;
            found << rule->ip_cidr;
        }
        return found;
    }

    std::shared_ptr<RouteRule> RouteProfile::MakeEndpointRule(int endpointProfileID) {
        const auto endpoint = dataManager->profilesRepo->GetProfile(endpointProfileID);
        auto rule = std::make_shared<RouteRule>();
        rule->type = endpointPreferredBy;
        rule->outboundID = endpointProfileID;
        rule->name = endpoint && endpoint->outbound ? QObject::tr("%1 route prefer").arg(endpoint->outbound->shownName()) : QObject::tr("Endpoint");
        return rule;
    }

    QList<int> RouteProfile::endpointRuleTargets() const {
        QList<int> targets;
        const auto add = [&targets](int target) {
            if (!targets.contains(target)) targets << target;
        };
        for (const int endpoint : endpointProfileIDs) {
            add(endpoint);
            if (innerHopEndpointIDs.contains(endpoint)) std::ranges::for_each(AuxEndpointInnerHops(endpoint), add);
        }
        return targets;
    }

    void RouteProfile::SyncEndpointRules() {
        if (isRaw) return;
        auto missing = endpointRuleTargets();
        Rules.removeIf([&missing](const std::shared_ptr<RouteRule> &rule) { return rule->type == endpointPreferredBy && !missing.removeOne(rule->outboundID); });
        for (const int endpoint : missing) Rules << MakeEndpointRule(endpoint);
    }
}
