// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/RuleJson.h"

#include "include/database/entities/RouteProfile.h"
#include "include/engine/services/FieldReader.h"

#include <QJsonArray>
#include <QStringList>

#include <optional>

using namespace Qt::StringLiterals;

namespace Engine::RuleJson {
    namespace {
        using Configs::RouteProfile;
        using Configs::RouteRule;

        // How the value of an attribute looks in JSON.
        enum class ValueKind { Flag, Choice, Outbound, List, Text };

        ValueKind kindOf(const QString &attribute) {
            switch (RouteRule::get_input_type(attribute)) {
                case Configs::trufalse: return ValueKind::Flag;
                case Configs::select: return attribute == "outbound"_L1 ? ValueKind::Outbound : ValueKind::Choice;
                case Configs::text: break;
            }
            return RouteRule::is_list_attribute(attribute) ? ValueKind::List : ValueKind::Text;
        }

        QString nameOf(ValueKind kind) {
            switch (kind) {
                case ValueKind::Flag: return u"bool"_s;
                case ValueKind::Choice: return u"select"_s;
                case ValueKind::Outbound: return u"outbound"_s;
                case ValueKind::List: return u"list"_s;
                case ValueKind::Text: break;
            }
            return u"text"_s;
        }

        // Also those that only another system has or that only old versions wrote: what was read can be sent back without a loss.
        const QStringList &exchangedAttributes() {
            static const auto all = [] {
                auto names = RouteRule::get_attributes();
                for (const auto &name : {u"wifi_ssid"_s, u"wifi_bssid"_s, u"sniffers"_s}) {
                    if (!names.contains(name)) names << name;
                }
                return names;
            }();
            return all;
        }

        bool isWritten(const RouteRule &rule, const QString &attribute) {
            if (attribute == "action"_L1) return true;
            if (attribute == "sniffers"_L1) return !rule.sniffers.isEmpty();
            if (attribute == "outbound"_L1 && RouteRule::action_scope(attribute).contains(rule.action)) return true;
            return !RouteRule::is_attribute_at_default(rule, attribute);
        }

        QJsonValue valueOf(const RouteRule &rule, const QString &attribute) {
            const auto kind = kindOf(attribute);
            if (kind == ValueKind::Flag) return rule.get_current_value_bool(attribute) == "true"_L1;
            if (kind == ValueKind::Outbound) return rule.outboundID;
            const auto values = attribute == "sniffers"_L1 ? rule.sniffers : rule.get_current_value_string(attribute);
            return kind == ValueKind::List ? QJsonValue(QJsonArray::fromStringList(values)) : QJsonValue(values.value(0));
        }

        // Numbers are fine where text is expected: ports, for one.
        std::optional<QString> scalarText(const QJsonValue &json) {
            if (json.isString()) return json.toString();
            const auto number = WholeNumber(json);
            return number ? std::optional(QString::number(*number)) : std::nullopt;
        }

        std::optional<QStringList> scalarTexts(const QJsonValue &json) {
            if (json.isString()) return QStringList{json.toString()};
            if (!json.isArray()) return std::nullopt;
            QStringList texts;
            for (const auto &item : json.toArray()) {
                const auto text = scalarText(item);
                if (!text) return std::nullopt;
                texts << *text;
            }
            return texts;
        }

        // The value as a rule takes it. None if it is of another kind; then *expected says which one it should be.
        std::optional<QStringList> readValue(ValueKind kind, const QJsonValue &json, QString *expected) {
            switch (kind) {
                case ValueKind::Flag:
                    *expected = u"true or false"_s;
                    if (!json.isBool()) return std::nullopt;
                    return QStringList{json.toBool() ? u"true"_s : u"false"_s};
                case ValueKind::Outbound:
                    *expected = u"an outbound number"_s;
                    if (const auto id = WholeNumber(json)) return QStringList{QString::number(*id)};
                    return std::nullopt;
                case ValueKind::List: *expected = u"an array of strings"_s; return scalarTexts(json);
                case ValueKind::Choice:
                case ValueKind::Text: break;
            }
            *expected = u"a string"_s;
            if (const auto text = scalarText(json)) return QStringList{*text};
            return std::nullopt;
        }

        std::shared_ptr<RouteRule> emptyRule(Configs::ruleType type) {
            return type == Configs::custom ? std::make_shared<RouteRule>() : RouteProfile::NewSimpleRule(type);
        }

        // Puts the attributes into the rule, except those that its type fixes. Returns what is wrong with them.
        QString fillIn(RouteRule &rule, const QJsonObject &attributes) {
            for (auto it = attributes.begin(); it != attributes.end(); ++it) {
                if (it.value().isNull()) continue;
                QString expected;
                const auto values = readValue(kindOf(it.key()), it.value(), &expected);
                if (!values) return u"\"%1\" must be %2"_s.arg(it.key(), expected);
                if (rule.canEditAttr(it.key())) rule.set_field_value(it.key(), *values);
            }
            return {};
        }
    }

    QJsonObject Schema() {
        QJsonArray attributes;
        for (const auto &name : RouteRule::get_attributes()) {
            attributes << QJsonObject{{"name", name},
                                      {"kind", nameOf(kindOf(name))},
                                      {"match", RouteRule::is_match_attribute(name)},
                                      {"values", QJsonArray::fromStringList(RouteRule::get_values_for_field(name))},
                                      {"actions", QJsonArray::fromStringList(RouteRule::action_scope(name))}};
        }
        QJsonArray types;
        for (int type = Configs::custom; type <= Configs::endpointPreferredBy; ++type) types << Configs::ruleTypeToToken(type);
        QJsonArray outbounds;
        for (const int id : {Configs::proxyID, Configs::directID, Configs::blockID, Configs::warpBypassID}) {
            outbounds << QJsonObject{{"id", id}, {"name", Configs::outboundIDToString(id)}};
        }
        return {{"attributes", attributes}, {"rule_types", types}, {"outbounds", outbounds}};
    }

    QJsonObject Write(const RouteRule &rule) {
        QJsonObject attributes;
        for (const auto &name : exchangedAttributes()) {
            if (isWritten(rule, name)) attributes.insert(name, valueOf(rule, name));
        }
        return {{"type", Configs::ruleTypeToToken(rule.type)},
                {"name", rule.name},
                {"disabled", rule.disabled},
                {"remote", rule.remote},
                {"attributes", attributes}};
    }

    std::shared_ptr<RouteRule> Read(const QJsonValue &json, QString *problem) {
        const auto refuse = [problem](const QString &why) {
            *problem = why;
            return nullptr;
        };
        if (!json.isObject()) return refuse(u"must be an object"_s);

        FieldReader fields(json.toObject());
        const auto token = fields.text(u"type"_s).value_or(u"custom"_s);
        const auto name = fields.text(u"name"_s);
        const auto isDisabled = fields.flag(u"disabled"_s);
        const auto isRemote = fields.flag(u"remote"_s);
        if (!fields.problem().isEmpty()) return refuse(fields.problem());

        const auto type = Configs::tokenToRuleType(token);
        if (Configs::ruleTypeToToken(type) != token) return refuse(u"unknown type \"%1\""_s.arg(token));

        const auto given = json.toObject().value("attributes"_L1);
        if (fields.has(u"attributes"_s) && !given.isObject()) return refuse(u"\"attributes\" must be an object"_s);
        const auto attributes = given.toObject();
        for (const auto &key : attributes.keys()) {
            if (!exchangedAttributes().contains(key)) return refuse(u"unknown attribute \"%1\""_s.arg(key));
        }

        // Such a rule is made for its endpoint and has nothing else to set.
        if (type == Configs::endpointPreferredBy) {
            const auto endpoint = WholeNumber(attributes.value("outbound"_L1));
            if (!endpoint || *endpoint < 0) return refuse(u"an endpoint rule needs its endpoint's profile id in \"outbound\""_s);
            return RouteProfile::MakeEndpointRule(*endpoint);
        }

        auto rule = emptyRule(type);
        if (rule == nullptr) return refuse(u"unknown type \"%1\""_s.arg(token));
        if (name) rule->name = *name;
        if (const auto wrong = fillIn(*rule, attributes); !wrong.isEmpty()) return refuse(wrong);
        rule->disabled = isDisabled.value_or(rule->disabled);
        // Without it the next update of a remote profile would not replace the rule any more.
        rule->remote = isRemote.value_or(rule->remote);
        return rule;
    }
}
