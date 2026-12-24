// FenOsa · 2026-12-23 · GPL-3.0
#include "include/routing/SourceRules.h"

#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>

#include <algorithm>
#include <memory>

namespace Routing {
    namespace {
        using RuleList = QList<std::shared_ptr<Configs::RouteRule>>;

        RuleList newSourceRules(const Configs::RouteProfile &profile, const Configs::RouteProfile &fetched) {
            QSet<QString> switchedOff;
            for (const auto &rule : profile.Rules)
                if (rule->remote && rule->disabled) switchedOff << rule->name;
            RuleList rules;
            for (const auto &rule : fetched.Rules) {
                if (rule->type == Configs::endpointPreferredBy) continue; // made for the endpoints of this profile, not for others
                rule->remote = true;
                if (switchedOff.contains(rule->name)) rule->disabled = true;
                rules << rule;
            }
            return rules;
        }

        struct ComparableRule {
            QJsonObject rule;
            QList<int> servers;
            bool operator==(const ComparableRule &) const = default;
        };

        QList<ComparableRule> comparableRules(const Configs::RouteProfile &profile) {
            QList<ComparableRule> rules;
            for (const auto &rule : profile.Rules) rules << ComparableRule{rule->to_share_json(), rule->providerIds};
            return rules;
        }
    }

    void ReplaceSourceRules(Configs::RouteProfile &profile, const Configs::RouteProfile &fetched) {
        const auto fresh = newSourceRules(profile, fetched);
        auto places = std::count_if(profile.Rules.cbegin(), profile.Rules.cend(), [](const auto &rule) { return rule->remote; });
        RuleList rules = places == 0 ? fresh : RuleList();
        auto next = fresh.cbegin();
        for (const auto &rule : profile.Rules) {
            if (!rule->remote) {
                rules << rule;
                continue;
            }
            if (next != fresh.cend()) rules << *next++;
            if (--places == 0) rules.append(next, fresh.cend());
        }
        profile.isRaw = false;
        profile.rawRoute.clear();
        profile.Rules = rules;
        profile.SyncEndpointRules();
    }

    bool SameRouting(const Configs::RouteProfile &one, const Configs::RouteProfile &other) {
        // Always all rules: reading one whose server is gone tells the user so in the log.
        const auto rules = comparableRules(one);
        const auto otherRules = comparableRules(other);
        return one.defaultOutboundID == other.defaultOutboundID && one.isRaw == other.isRaw && one.rawRoute == other.rawRoute && rules == otherRules;
    }
}
