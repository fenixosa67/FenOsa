// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/RouteProfile.h"

#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/RuleAttributes.h"
#include "include/validation/ValidationText.h"

#include <algorithm>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        struct LineType {
            QLatin1StringView prefix;
            QLatin1StringView attribute;
            SimpleKind kind;
            QStringList RouteRule::*values;
            bool lowercase = false; // the core compares with the host in lower case
        };

        // In the order in which a rule is written as lines.
        constexpr LineType lineTypes[] = {
            {"domain"_L1, "domain"_L1, SimpleKind::Address, &RouteRule::domain, true},
            {"suffix"_L1, "domain_suffix"_L1, SimpleKind::Address, &RouteRule::domain_suffix, true},
            {"keyword"_L1, "domain_keyword"_L1, SimpleKind::Address, &RouteRule::domain_keyword, true},
            {"regex"_L1, "domain_regex"_L1, SimpleKind::Address, &RouteRule::domain_regex}, // where \D is not \d
            {"ruleset"_L1, "rule_set"_L1, SimpleKind::Address, &RouteRule::rule_set},
            {"ip"_L1, "ip_cidr"_L1, SimpleKind::Address, &RouteRule::ip_cidr},
            {"processName"_L1, "process_name"_L1, SimpleKind::ProcessName, &RouteRule::process_name},
            {"processPath"_L1, "process_path"_L1, SimpleKind::ProcessPath, &RouteRule::process_path},
        };

        const LineType *lineTypeOf(QStringView name, QLatin1StringView LineType::*as) {
            const auto *found = std::ranges::find_if(lineTypes, [&](const LineType &type) { return name == type.*as; });
            return found == std::end(lineTypes) ? nullptr : found;
        }

        struct SimpleLine {
            const LineType *type = nullptr; // none if it starts with something else
            QString value;                  // as it is stored

            explicit SimpleLine(const QString &line) {
                const auto colon = line.indexOf(':');
                if (colon < 0) return;
                type = lineTypeOf(QStringView(line).first(colon).trimmed(), &LineType::prefix);
                value = line.sliced(colon + 1).trimmed();
                if (type && type->lowercase) value = value.toLower();
            }

            [[nodiscard]] bool isIn(const RouteRule &rule) const { return (rule.*type->values).contains(value); }

            void addTo(RouteRule &rule) const {
                if (!isIn(rule)) (rule.*type->values) << value;
            }
        };

        // Why a line cannot be used; empty when it can.
        QString refusalOf(const QString &line) {
            const auto issue = RouteProfile::CheckSimpleRule(line);
            return issue.severity == Validation::Severity::Error ? issue.message : QString();
        }

        // Whether the rule is one of the own rules of a server, of this kind.
        bool isServerRule(const RouteRule &rule, SimpleKind kind) {
            if (rule.type != custom || rule.disabled || rule.action != "route"_L1 || rule.outboundID < 0 || !rule.has_match_conditions()) return false;
            return std::ranges::all_of(RouteRule::attribute_table(), [&](const RouteRuleAttribute &attribute) {
                if (attribute.name == "outbound"_L1) return true;
                const auto *line = lineTypeOf(attribute.name, &LineType::attribute);
                return (line && line->kind == kind) || RouteRule::is_attribute_at_default(rule, attribute.name);
            });
        }
    }

    RuleIssue RouteProfile::CheckSimpleRule(const QString &raw) {
        const auto text = raw.trimmed();
        if (text.isEmpty()) return {};
        const SimpleLine line(text);
        if (!line.type) return {.message = ValidationText::tr("Start the line with domain:, suffix:, keyword:, regex:, ruleset:, ip:, processName: or processPath:.")};
        const QString attribute = line.type->attribute;
        if (line.value.isEmpty()) return {.attr = attribute, .message = ValidationText::tr("Add a value after \"%1:\".").arg(line.type->prefix)};
        return RouteRule::check_value(attribute, line.value);
    }

    std::shared_ptr<RouteRule> RouteProfile::NewSimpleRule(ruleType type) {
        const auto *simple = SimpleTypeOf(type);
        if (!simple) return nullptr;
        auto rule = std::make_shared<RouteRule>();
        rule->type = type;
        rule->name = simple->name;
        if (simple->action == block) rule->action = u"reject"_s;
        else rule->outboundID = simple->action == proxy ? proxyID : simple->action == warpBypass ? warpBypassID : directID;
        return rule;
    }

    QString RouteProfile::GetSimpleRules(simpleAction action) const {
        QString text;
        for (const auto &rule : Rules) {
            const auto *simple = SimpleTypeOf(rule->type);
            if (!simple || simple->action != action) continue;
            for (const auto &type : lineTypes)
                for (const auto &value : (*rule).*type.values) text += QString(type.prefix) + ':'_L1 + value + '\n'_L1;
        }
        return text;
    }

    QString RouteProfile::UpdateSimpleRules(const QString &content, simpleAction action, const QString &label) {
        const auto ruleOf = [this](ruleType type) {
            return std::ranges::find(Rules, static_cast<int>(type), [](const auto &rule) { return rule->type; });
        };
        for (const auto kind : {SimpleKind::Address, SimpleKind::ProcessName, SimpleKind::ProcessPath}) {
            const auto type = SimpleTypeFor(kind, action).type;
            const auto fresh = NewSimpleRule(type);
            const auto old = ruleOf(type);
            if (old == Rules.end()) {
                Rules << fresh;
                continue;
            }
            fresh->disabled = (*old)->disabled;
            fresh->remote = (*old)->remote;
            fresh->providerIds = (*old)->providerIds;
            *old = fresh;
        }

        QString refused;
        const auto lines = content.split('\n');
        for (qsizetype i = 0; i < lines.size(); ++i) {
            const auto text = lines[i].trimmed();
            if (text.isEmpty()) continue;
            if (const auto why = refusalOf(text); !why.isEmpty()) {
                refused += ValidationText::tr("Line %1 of the %2 rules (\"%3\"): %4").arg(QString::number(i + 1), label.isEmpty() ? simpleActionToString(action) : label, text, why) + '\n'_L1;
                continue;
            }
            const SimpleLine line(text);
            line.addTo(**ruleOf(SimpleTypeFor(line.type->kind, action).type));
        }
        Rules.removeIf([](const std::shared_ptr<RouteRule> &rule) { return rule->isEmpty(); });
        return refused;
    }

    QList<std::shared_ptr<RouteRule>> RouteProfile::rulesOf(const SimpleTarget &target, SimpleKind kind) const {
        QList<std::shared_ptr<RouteRule>> found;
        const auto type = SimpleTypeFor(kind, target.action).type;
        std::ranges::copy_if(Rules, std::back_inserter(found), [&](const std::shared_ptr<RouteRule> &rule) {
            return target.isServer() ? rule->outboundID == target.serverID && isServerRule(*rule, kind) : rule->type == type;
        });
        return found;
    }

    std::shared_ptr<RouteRule> RouteProfile::newServerRule(int serverID, SimpleKind kind) const {
        const auto server = dataManager->profilesRepo->GetProfile(serverID);
        if (!server) return nullptr;
        // As the list of servers shows it, which gives those without a name their address.
        const auto title = server->name.trimmed().isEmpty() && server->outbound ? server->outbound->titleWithType() : server->name;
        const auto base = (kind == SimpleKind::Address ? u"%1 (address)"_s : kind == SimpleKind::ProcessName ? u"%1 (process)"_s : u"%1 (process path)"_s).arg(title);

        auto rule = std::make_shared<RouteRule>();
        rule->outboundID = serverID;
        rule->name = base;
        // Names have to differ, and this one says what the rule is for.
        for (int number = 2; std::ranges::any_of(Rules, [&rule](const auto &other) { return other->name == rule->name; }); ++number) rule->name = base + ' '_L1 + QString::number(number);
        return rule;
    }

    bool RouteProfile::AppendSimpleRule(const QString &raw, const SimpleTarget &target, QString *why) {
        const auto text = raw.trimmed();
        if (text.isEmpty()) return false;
        if (const auto refusal = refusalOf(text); !refusal.isEmpty()) {
            if (why) *why = refusal;
            return false;
        }
        const SimpleLine line(text);
        const auto kind = line.type->kind;
        auto rule = rulesOf(target, kind).value(0);
        if (!rule) {
            rule = target.isServer() ? newServerRule(target.serverID, kind) : NewSimpleRule(SimpleTypeFor(kind, target.action).type);
            if (!rule) return false;
            Rules << rule;
        }
        line.addTo(*rule);
        return true;
    }
}
