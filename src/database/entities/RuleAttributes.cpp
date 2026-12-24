// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/RuleAttributes.h"

#include "include/base/App.h"
#include "include/database/Choices.h"

#include <QHash>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        QJsonValue asNumber(const QString &value, bool) {
            return value.toInt();
        }

        QJsonValue asPositive(const QString &value, bool) {
            const int number = value.toInt();
            return number > 0 ? QJsonValue(number) : QJsonValue(QJsonValue::Undefined);
        }

        QJsonValue asRuleSet(const QString &value, bool forView) {
            return forView ? value : get_rule_set_name(value);
        }

        const QStringList rejectMethods{u"default"_s, u"drop"_s, u"reply"_s};

        // The core refuses an unknown one.
        QJsonValue asRejectMethod(const QString &value, bool) {
            const auto method = value.toLower();
            return rejectMethods.contains(method) ? QJsonValue(method) : QJsonValue(QJsonValue::Undefined);
        }

        QString checkRejectMethod(const QString &value, Validation::Severity &) {
            return Validation::OneOf(value.toLower(), rejectMethods);
        }

        QStringList actions() {
            QStringList all{u"route"_s, u"reject"_s, u"hijack-dns"_s, u"route-options"_s, u"sniff"_s, u"resolve"_s};
            if (getOS() == Linux) all.insert(1, u"bypass"_s);
            return all;
        }

        QList<RouteRuleAttribute> makeTable() {
            using R = RouteRule;
            const QStringList routes{u"route"_s, u"route-options"_s, u"bypass"_s};
            return {
                {.name = u"ip_version"_s, .member = &R::ip_version, .column = "ip_version", .choices = {u"4"_s, u"6"_s}, .write = asNumber},
                {.name = u"network"_s, .member = &R::network, .column = "network", .choices = {u"tcp"_s, u"udp"_s, u"icmp"_s}},
                {.name = u"protocol"_s, .member = &R::protocol, .column = "protocol",
                 .choices = {u"http"_s, u"tls"_s, u"quic"_s, u"stun"_s, u"dns"_s, u"bittorrent"_s, u"dtls"_s, u"ssh"_s, u"rdp"_s, u"ntp"_s}},
                {.name = u"inbound"_s, .member = &R::inbound, .column = "inbound_json"},
                {.name = u"domain"_s, .member = &R::domain, .column = "domain_json", .check = RuleChecks::Domain},
                {.name = u"domain_suffix"_s, .member = &R::domain_suffix, .column = "domain_suffix_json", .check = RuleChecks::Domain},
                {.name = u"domain_keyword"_s, .member = &R::domain_keyword, .column = "domain_keyword_json", .check = RuleChecks::Domain},
                {.name = u"domain_regex"_s, .member = &R::domain_regex, .column = "domain_regex_json", .check = RuleChecks::Regex},
                {.name = u"source_ip_cidr"_s, .member = &R::source_ip_cidr, .column = "source_ip_cidr_json", .check = RuleChecks::Address},
                {.name = u"source_ip_is_private"_s, .member = &R::source_ip_is_private, .column = "source_ip_is_private"},
                {.name = u"ip_cidr"_s, .member = &R::ip_cidr, .column = "ip_cidr_json", .check = RuleChecks::Address},
                {.name = u"ip_is_private"_s, .member = &R::ip_is_private, .column = "ip_is_private"},
                {.name = u"source_port"_s, .member = &R::source_port, .column = "source_port_json", .check = RuleChecks::SourcePort, .write = asNumber},
                {.name = u"source_port_range"_s, .member = &R::source_port_range, .column = "source_port_range_json", .check = RuleChecks::PortRange},
                {.name = u"port"_s, .member = &R::port, .column = "port_json", .check = RuleChecks::Port, .write = asNumber},
                {.name = u"port_range"_s, .member = &R::port_range, .column = "port_range_json", .check = RuleChecks::PortRange},
                {.name = u"process_name"_s, .member = &R::process_name, .column = "process_name_json", .check = RuleChecks::ProcessName},
                {.name = u"process_path"_s, .member = &R::process_path, .column = "process_path_json", .check = RuleChecks::ProcessPath},
                {.name = u"process_path_regex"_s, .member = &R::process_path_regex, .column = "process_path_regex_json", .check = RuleChecks::Regex},
                {.name = u"package_name"_s, .member = &R::package_name, .column = "package_name_json"},
                {.name = u"wifi_ssid"_s, .member = &R::wifi_ssid, .column = "wifi_ssid_json", .onMac = false},
                {.name = u"wifi_bssid"_s, .member = &R::wifi_bssid, .column = "wifi_bssid_json", .onMac = false},
                {.name = u"rule_set"_s, .member = &R::rule_set, .column = "rule_set_json", .check = RuleChecks::RuleSet, .write = asRuleSet},
                {.name = u"invert"_s, .member = &R::invert, .column = "invert"},

                {.name = u"action"_s, .choices = actions(), .alsoValid = {u"bypass"_s, u"direct"_s}},
                {.name = u"outbound"_s, .scope = {u"route"_s, u"bypass"_s}},
                {.name = u"override_address"_s, .member = &R::override_address, .column = "override_address", .scope = routes, .check = RuleChecks::OverrideAddress},
                {.name = u"override_port"_s, .member = &R::override_port, .column = "override_port", .scope = routes, .unset = u"0"_s, .check = RuleChecks::OverridePort, .write = asPositive},
                {.name = u"tls_fragment"_s, .member = &R::tls_fragment, .column = "tls_fragment", .scope = routes},
                {.name = u"tls_fragment_fallback_delay"_s, .member = &R::tls_fragment_fallback_delay, .column = "tls_fragment_fallback_delay", .scope = routes, .needs = u"tls_fragment"_s, .check = RuleChecks::Delay},
                {.name = u"tls_record_fragment"_s, .member = &R::tls_record_fragment, .column = "tls_record_fragment", .scope = routes},
                {.name = u"tls_spoof"_s, .member = &R::tls_spoof, .column = "tls_spoof", .scope = routes, .check = RuleChecks::SpoofedHost},
                {.name = u"tls_spoof_method"_s, .member = &R::tls_spoof_method, .column = "tls_spoof_method", .scope = routes, .needs = u"tls_spoof"_s,
                 .choices = {u"wrong-sequence"_s, u"wrong-checksum"_s, u"wrong-ack"_s, u"wrong-md5"_s, u"wrong-timestamp"_s}},
                {.name = u"method"_s, .member = &R::rejectMethod, .column = "reject_method", .scope = {u"reject"_s}, .choices = rejectMethods, .check = checkRejectMethod, .write = asRejectMethod},
                {.name = u"no_drop"_s, .member = &R::no_drop, .column = "no_drop", .scope = {u"reject"_s}},
                {.name = u"override_destination"_s, .member = &R::sniffOverrideDest, .column = "sniff_override_dest", .scope = {u"sniff"_s}},
                {.name = u"strategy"_s, .member = &R::strategy, .column = "strategy", .scope = {u"resolve"_s}, .choices = DomainStrategies.sliced(1), .alsoValid = {u"as_is"_s}},
            };
        }

        QStringList trimmedItems(const QStringList &items) {
            QStringList kept;
            for (const auto &item : items)
                if (const auto text = item.trimmed(); !text.isEmpty()) kept << text;
            return kept;
        }

        bool isAction(const QString &attr) { return attr == "action"_L1; }
        bool isOutbound(const QString &attr) { return attr == "outbound"_L1; }
        bool isSniffers(const QString &attr) { return attr == "sniffers"_L1; }
    }

    const QList<RouteRuleAttribute> &RouteRule::attribute_table() {
        static const auto table = makeTable();
        return table;
    }

    const RouteRuleAttribute *RouteRuleAttribute::find(const QString &name) {
        static const auto places = [] {
            QHash<QString, const RouteRuleAttribute *> found;
            for (const auto &attribute : RouteRule::attribute_table()) found.insert(attribute.name, &attribute);
            return found;
        }();
        return places.value(name);
    }

    QStringList RouteRule::get_attributes() {
        static const auto names = [] {
            QStringList all;
            for (const auto &attribute : attribute_table())
                if (attribute.onMac || getOS() != Darwin) all << attribute.name;
            return all;
        }();
        return names;
    }

    inputType RouteRule::get_input_type(const QString &attr) {
        const auto *found = RouteRuleAttribute::find(attr);
        if (!found) return text;
        if (std::holds_alternative<bool RouteRule::*>(found->member)) return trufalse;
        return isOutbound(attr) || !found->choices.isEmpty() ? select : text;
    }

    QStringList RouteRule::get_values_for_field(const QString &attr) {
        const auto *found = RouteRuleAttribute::find(attr);
        if (!found || found->choices.isEmpty()) return {};
        // Any but the action can be left unset.
        return isAction(attr) ? found->choices : QStringList{QString()} + found->choices;
    }

    bool RouteRule::is_list_attribute(const QString &attr) {
        const auto *found = RouteRuleAttribute::find(attr);
        return isSniffers(attr) || (found && std::holds_alternative<QStringList RouteRule::*>(found->member));
    }

    bool RouteRule::is_match_attribute(const QString &attr) {
        const auto *found = RouteRuleAttribute::find(attr);
        return found && found->scope.isEmpty() && !isAction(attr);
    }

    QStringList RouteRule::action_scope(const QString &attr) {
        const auto *found = RouteRuleAttribute::find(attr);
        return found ? found->scope : QStringList();
    }

    bool RouteRule::is_attribute_at_default(const RouteRule &rule, const QString &attr) {
        if (isOutbound(attr)) return rule.outboundID == directID;
        const auto *found = RouteRuleAttribute::find(attr);
        if (!found) return true;
        if (const auto *flag = found->field<bool>(rule)) return !*flag;
        if (const auto *value = found->field<QString>(rule)) return isBlank(*value) || value->trimmed() == found->unset;
        if (const auto *items = found->field<QStringList>(rule)) return std::ranges::all_of(*items, isBlank);
        return true;
    }

    QStringList RouteRule::get_current_value_string(const QString &attr) const {
        if (isAction(attr)) return {action};
        if (isOutbound(attr)) return {QString::number(outboundID)};
        const auto *found = RouteRuleAttribute::find(attr);
        if (!found) return {};
        if (const auto *value = found->field<QString>(*this)) return {*value};
        const auto *items = found->field<QStringList>(*this);
        return items ? *items : QStringList();
    }

    QString RouteRule::get_current_value_bool(const QString &attr) const {
        const auto *found = RouteRuleAttribute::find(attr);
        const auto *flag = found ? found->field<bool>(*this) : nullptr;
        if (!flag) return {};
        return *flag ? u"true"_s : u"false"_s;
    }

    void RouteRule::set_field_value(const QString &attr, const QStringList &values) {
        const auto first = values.value(0).trimmed();
        if (isAction(attr)) {
            action = first.isEmpty() ? u"route"_s : first; // the core takes a missing one for this too
        } else if (isOutbound(attr)) {
            outboundID = first.toInt();
        } else if (isSniffers(attr)) {
            sniffers = trimmedItems(values);
        } else if (const auto *found = RouteRuleAttribute::find(attr == "reject_method"_L1 ? u"method"_s : attr)) { // an old name of it
            if (auto *flag = found->field<bool>(*this)) *flag = first == "true"_L1;
            else if (auto *value = found->field<QString>(*this)) *value = first;
            else if (auto *items = found->field<QStringList>(*this)) *items = trimmedItems(values);
        }
    }

    void RouteRule::clear_attribute_value(const QString &attr) {
        if (isOutbound(attr)) outboundID = directID;
        else if (!isAction(attr)) set_field_value(attr, {});
    }
}
