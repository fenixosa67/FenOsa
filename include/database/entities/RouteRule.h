// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/RuleSets.h"
#include "include/database/entities/RuleTypes.h"
#include "include/validation/Validation.h"

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace Configs {
    struct RouteRuleAttribute;

    // Something wrong with a rule.
    struct RuleIssue {
        Validation::Severity severity = Validation::Severity::Error;
        QString attr;
        QString message; // translated; none if empty
        QString value;   // the item, when the attribute is a list
        QString related; // the other attribute, when two do not fit together
    };

    // How the editor asks for an attribute.
    enum inputType { trufalse, select, text };

    // One rule of a routing profile: the traffic that meets its conditions goes where the action says.
    class RouteRule {
    public:
        QString name;
        int type = custom;
        bool disabled = false; // the build leaves it out
        // From the source of the profile, so the next update replaces it. Never shared, like the servers it is for: those of the
        // subscription that brought it; all of them if there are none.
        bool remote = false;
        QList<int> providerIds;

        // The conditions, named as in sing-box. Numbers are text here, as they were typed.
        QStringList inbound;
        QString ip_version;
        QString network;
        QString protocol;
        QStringList domain, domain_suffix, domain_keyword, domain_regex;
        QStringList source_ip_cidr, ip_cidr;
        bool source_ip_is_private = false;
        bool ip_is_private = false;
        QStringList source_port, source_port_range, port, port_range;
        QStringList process_name, process_path, process_path_regex, package_name;
        QStringList wifi_ssid, wifi_bssid;
        QStringList rule_set;
        bool invert = false;

        QString action = QStringLiteral("route");
        // Of the actions route and bypass.
        int outboundID = directID;
        QString override_address, override_port;
        bool tls_fragment = false;
        bool tls_record_fragment = false;
        QString tls_fragment_fallback_delay;
        QString tls_spoof, tls_spoof_method;
        // Of reject.
        QString rejectMethod;
        bool no_drop = false;
        // Of sniff. The sniffers are only kept: nothing reads them.
        QStringList sniffers;
        bool sniffOverrideDest = false;
        // Of resolve.
        QString strategy;

        // What the action really is: old profiles block and answer DNS with a route to a special outbound.
        [[nodiscard]] QString effective_action() const;

        // As the core takes it. The outbound is the tag, or its number while there is none. For a view it is the name of the server, and
        // the rule sets are as they were typed. Empty when the server is gone.
        [[nodiscard]] QJsonObject get_rule_json(bool forView = false, const QString &outboundTag = {}) const;
        // As it goes into a shared profile. Empty when the server is gone.
        [[nodiscard]] QJsonObject to_share_json() const;

        // --- The attributes by name: everything above that a rule in sing-box has too.

        static const QList<RouteRuleAttribute> &attribute_table();
        static QStringList get_attributes(); // those of this system
        static inputType get_input_type(const QString &attr);
        static QStringList get_values_for_field(const QString &attr); // to choose from
        [[nodiscard]] static bool is_list_attribute(const QString &attr);
        [[nodiscard]] static bool is_match_attribute(const QString &attr);         // a condition
        [[nodiscard]] static QStringList action_scope(const QString &attr);        // the actions it is for; empty: any
        [[nodiscard]] static bool is_attribute_at_default(const RouteRule &rule, const QString &attr);
        [[nodiscard]] QStringList get_current_value_string(const QString &attr) const; // of all but the flags
        [[nodiscard]] QString get_current_value_bool(const QString &attr) const;       // "true" or "false" of a flag
        void set_field_value(const QString &attr, const QStringList &values);
        void clear_attribute_value(const QString &attr);
        // A simple rule only holds the lines of its kind.
        [[nodiscard]] bool canEditAttr(const QString &attr) const;

        // --- Checks

        // Nothing is set, so there is nothing to keep.
        [[nodiscard]] bool isEmpty() const;
        [[nodiscard]] bool has_match_conditions() const;
        // A user's rule that the build leaves out, since without conditions it would take all traffic.
        [[nodiscard]] bool build_skips() const;
        // Of a value by itself: a text, or an item of a list.
        [[nodiscard]] static RuleIssue check_value(const QString &attr, const QString &value);
        // Everything that the core would refuse, and what makes the rule do something else than it says.
        [[nodiscard]] QList<RuleIssue> validate() const;

    private:
        [[nodiscard]] bool setsRouteOption() const;
    };
}
