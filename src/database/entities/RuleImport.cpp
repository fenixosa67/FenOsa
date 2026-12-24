// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/RuleImport.h"

#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/RuleAttributes.h"
#include "include/validation/ValidationText.h"

#include <QObject>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        // Keys that are not attributes, and two that are read under names of their own.
        bool isRuleKey(const QString &key) {
            static const QStringList others{u"name"_s, u"type"_s, u"disabled"_s, u"reject_method"_s, u"sniffers"_s};
            return others.contains(key) || RouteRuleAttribute::find(key);
        }

        // Rules keep numbers as text.
        std::optional<QString> textFrom(const QJsonValue &value) {
            switch (value.type()) {
                case QJsonValue::Bool: return value.toBool() ? u"true"_s : u"false"_s;
                case QJsonValue::String: return value.toString();
                case QJsonValue::Double: {
                    const auto whole = value.toInteger();
                    return static_cast<double>(whole) == value.toDouble() ? QString::number(whole) : QString::number(value.toDouble());
                }
                default: return std::nullopt;
            }
        }

        std::optional<QStringList> textsFrom(const QJsonValue &value) {
            QStringList texts;
            const auto items = value.isArray() ? value.toArray() : QJsonArray{value};
            for (const auto &item : items) {
                const auto text = textFrom(item);
                if (!text) return std::nullopt;
                texts << *text;
            }
            return texts;
        }

        // A profile of another computer names servers by their names, and one of this computer by numbers.
        int outboundFrom(const QJsonValue &value, const QString &label, QStringList &notes) {
            if (value.isDouble()) {
                const int id = value.toInt();
                if (id == proxyID || id == directID || dataManager->profilesRepo->GetProfile(id)) return id;
                notes << u"outbound id %1 not found, using proxy"_s.arg(id);
            } else if (value.isString()) {
                const auto name = value.toString();
                for (const int known : {proxyID, directID, blockID, warpBypassID})
                    if (name == outboundIDToString(known)) return known;
                if (const auto server = dataManager->profilesRepo->GetProfileByName(name)) return server->id;
                notes << u"outbound \"%1\" not found, using proxy"_s.arg(name);
            } else {
                notes << ValidationText::tr("Rule \"%1\": the outbound is neither a profile name nor an id, so it uses proxy.").arg(label);
            }
            return proxyID;
        }

        QString described(const RuleIssue &issue) {
            if (issue.value.isEmpty()) return ValidationText::tr("%1: %2").arg(issue.attr, issue.message);
            const auto value = issue.value.size() > 60 ? issue.value.first(59) + u'…' : issue.value;
            return ValidationText::tr("%1 (\"%2\"): %3").arg(issue.attr, value, issue.message);
        }

        class Repair {
        public:
            Repair(RouteRule &rule, const QString &label, QStringList &notes) :
                rule(rule), label(label), notes(notes) {}

            // False if the rule has to go.
            bool run() {
                // Each turn puts one error right; the limit is only there in case one does not go away.
                for (int turn = 0; turn < 64; ++turn) {
                    const auto issues = rule.validate();
                    const auto error = std::ranges::find(issues, Validation::Severity::Error, &RuleIssue::severity);
                    if (error == issues.end()) {
                        for (const auto &issue : issues) notes << ValidationText::tr("Rule \"%1\": %2").arg(label, described(issue));
                        return true;
                    }
                    if (!repaired(*error)) {
                        notes << ValidationText::tr("Rule \"%1\" was dropped: %2").arg(label, described(*error));
                        return false;
                    }
                }
                return false;
            }

        private:
            bool repaired(const RuleIssue &error) {
                // With fewer items a rule takes less, unless it is inverted.
                if (!rule.invert && !error.value.isEmpty() && RouteRule::is_list_attribute(error.attr)) return withoutBadItems(error.attr);
                if (error.attr == "action"_L1 || RouteRule::is_match_attribute(error.attr)) return false;
                if (error.attr == "outbound"_L1) {
                    rule.outboundID = proxyID;
                    notes << ValidationText::tr("Rule \"%1\" now uses the proxy outbound: %2").arg(label, error.message);
                } else {
                    rule.clear_attribute_value(error.attr);
                    notes << ValidationText::tr("Rule \"%1\": %2 was cleared: %3").arg(label, error.attr, error.message);
                }
                return true;
            }

            bool withoutBadItems(const QString &attribute) {
                QStringList good, removed;
                for (const auto &item : rule.get_current_value_string(attribute)) {
                    const auto issue = RouteRule::check_value(attribute, item);
                    if (issue.message.isEmpty() || issue.severity != Validation::Severity::Error) good << item;
                    else removed << ValidationText::tr("Rule \"%1\": removed the item %2").arg(label, described(issue));
                }
                // Without this condition it would take more.
                if (good.isEmpty() && rule.type == custom && RouteRule::is_match_attribute(attribute)) return false;
                notes << removed;
                rule.set_field_value(attribute, good);
                return true;
            }

            RouteRule &rule;
            const QString &label;
            QStringList &notes;
        };
    }

    std::shared_ptr<RouteRule> RuleFromJson(const QJsonObject &json, int position, QStringList &notes) {
        auto rule = std::make_shared<RouteRule>();
        rule->name = json["name"_L1].toString();
        rule->type = tokenToRuleType(json["type"_L1].toString());
        rule->disabled = json["disabled"_L1].toBool();
        if (rule->type == endpointPreferredBy) {
            rule->outboundID = json["outbound"_L1].toInt(proxyID);
            return rule;
        }

        const auto label = rule->name.isEmpty() ? u"#%1"_s.arg(position) : rule->name;
        const auto keys = json.keys();
        if (const auto unknown = std::ranges::find_if_not(keys, isRuleKey); unknown != keys.end()) {
            notes << u"rule \"%1\" dropped: unsupported field \"%2\""_s.arg(label, *unknown);
            return nullptr;
        }
        for (const auto &key : keys) {
            const auto value = json[key];
            if (key == "outbound"_L1) {
                rule->outboundID = outboundFrom(value, label, notes);
                continue;
            }
            if (key == "name"_L1 || key == "type"_L1 || key == "disabled"_L1) continue;
            const auto texts = textsFrom(value);
            if (texts) {
                if (texts->size() > 1 && !RouteRule::is_list_attribute(key))
                    notes << ValidationText::tr("Rule \"%1\": %2 takes one value, so only \"%3\" was kept.").arg(label, key, texts->first());
                rule->set_field_value(key, *texts);
            } else if (RouteRule::is_match_attribute(key)) {
                notes << ValidationText::tr("Rule \"%1\" was dropped: %2 holds something other than text, numbers or booleans.").arg(label, key);
                return nullptr;
            } else {
                notes << ValidationText::tr("Rule \"%1\": %2 holds something other than text, numbers or booleans, so it was ignored.").arg(label, key);
            }
        }
        return Repair(*rule, label, notes).run() ? rule : nullptr;
    }

    std::optional<QList<std::shared_ptr<RouteRule>>> RulesFromJson(const QJsonArray &array, QStringList &notes, QString &error) {
        if (array.isEmpty()) {
            error = QObject::tr("Input is not a valid json array");
            return std::nullopt;
        }
        QList<std::shared_ptr<RouteRule>> rules;
        QStringList found;
        int position = 0, unnamed = 0;
        for (const auto &item : array) {
            if (!item.isObject()) {
                error = u"expected array of json objects but have member of type '%1'"_s.arg(item.type());
                return std::nullopt;
            }
            const auto rule = RuleFromJson(item.toObject(), ++position, found);
            if (!rule) continue;
            // A bare list brings no endpoints: only one that is here already will do.
            if (rule->type == endpointPreferredBy && !dataManager->profilesRepo->GetProfile(rule->outboundID)) {
                found << u"rule \"%1\" dropped: endpoint %2 not found"_s.arg(rule->name.isEmpty() ? u"#%1"_s.arg(position) : rule->name).arg(rule->outboundID);
                continue;
            }
            if (rule->name.isEmpty()) rule->name = u"imported rule #%1"_s.arg(++unnamed);
            rules << rule;
        }
        if (rules.isEmpty()) {
            error = QObject::tr("No rule in the list can be used:") + u'\n' + found.join('\n');
            return std::nullopt;
        }
        notes << found;
        return rules;
    }
}
