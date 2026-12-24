// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/ProcessRules.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/RuleAttributes.h"
#include "include/validation/ValidationText.h"

#include <algorithm>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        using Validation::Severity;

        // "name:1234", but not an IPv6 address.
        bool endsWithPort(const QString &value) {
            const auto colon = value.indexOf(u':');
            if (colon < 1 || colon != value.lastIndexOf(u':')) return false;
            const auto port = QStringView(value).sliced(colon + 1);
            return !port.isEmpty() && std::ranges::all_of(port, [](QChar c) { return c >= u'0' && c <= u'9'; });
        }

        bool inBrackets(const QString &value) {
            return value.startsWith(u'[') && value.endsWith(u']');
        }

        QString withoutEnds(const QString &value) {
            return value.sliced(1, std::max<qsizetype>(value.size() - 2, 0));
        }

        bool hasDrive(const QString &path) {
            return path.size() > 2 && path[0].isLetter() && path[1] == u':' && (path[2] == u'\\' || path[2] == u'/');
        }

        QString checkPort(const QString &value, const char *aboutRange) {
            if (value.contains(u':') || value.contains(u'-')) return ValidationText::tr(aboutRange);
            return value == "0"_L1 ? QString() : Validation::Port(value); // 0 is a port for the core
        }
    }

    // The core takes any text as a condition. What is said here is that it can never be true.

    QString RuleChecks::Domain(const QString &value, Severity &severity) {
        severity = Severity::Warning;
        if (value.contains("://"_L1)) return ValidationText::tr("Write only the domain, without a scheme such as https://; as written, this never matches.");
        if (std::ranges::any_of(value, [](QChar c) { return c.isSpace(); })) return ValidationText::tr("A domain has no spaces in it, so this never matches.");
        if (value.contains(u'/')) return ValidationText::tr("Write only the domain, without a path; as written, this never matches.");
        if (value.contains(u':')) return ValidationText::tr("A domain has no port or ':' in it, so this never matches; match ports and IP addresses with conditions of their own.");
        if (value != value.toLower()) return ValidationText::tr("The core compares lowercase host names, so this never matches; write it in lowercase.");
        return {};
    }

    QString RuleChecks::ProcessName(const QString &value, Severity &severity) {
        severity = Severity::Warning;
        if (value.contains(u'/') || value.contains(u'\\'))
            return ValidationText::tr("Write only the program's file name, such as chrome.exe; a name with a path never matches. Match a full path with a process path condition instead.");
        const auto known = ProcessRules::KnownSpelling(u"process_name"_s, value);
        return known.isEmpty() ? QString() : ValidationText::tr("The core reports this program as %1 and compares names letter for letter, case included, so this never matches.").arg(known);
    }

    QString RuleChecks::ProcessPath(const QString &value, Severity &severity) {
        severity = Severity::Warning;
        // Of any system: a shared profile may come from another one.
        if (!value.startsWith(u'/') && !value.startsWith(u'\\') && !hasDrive(value)) return ValidationText::tr("Write the full path, such as C:\\Program Files\\App\\app.exe or /usr/bin/app.");
        if (value.size() > 2 && value[1] == u':' && value.contains(u'/')) return ValidationText::tr("Windows reports program paths with \\, so a path written with / never matches.");
        const auto known = ProcessRules::KnownSpelling(u"process_path"_s, value);
        return known.isEmpty() ? QString() : ValidationText::tr("The core reports this path as %1 and compares it letter for letter, case included, so this never matches.").arg(known);
    }

    QString RuleChecks::Regex(const QString &value, Severity &severity) {
        severity = Severity::Warning;
        return Validation::GoRegex(value);
    }

    // The core refuses to start with the rest.

    QString RuleChecks::Address(const QString &value, Severity &) {
        return Validation::Cidr(value, Validation::Family::Any, true);
    }

    QString RuleChecks::SourcePort(const QString &value, Severity &) {
        return checkPort(value, QT_TRANSLATE_NOOP("Validation", "A range goes in source_port_range, written like 1000:2000."));
    }

    QString RuleChecks::Port(const QString &value, Severity &) {
        return checkPort(value, QT_TRANSLATE_NOOP("Validation", "A range goes in port_range, written like 1000:2000."));
    }

    QString RuleChecks::PortRange(const QString &value, Severity &severity) {
        constexpr Validation::PortRangeStyle style{Validation::RangeSep::Colon, false, true, false};
        if (const auto problem = Validation::PortRange(value, style); !problem.isEmpty()) return problem;
        severity = Severity::Warning;
        return Validation::PortRangeOrder(value, style);
    }

    QString RuleChecks::RuleSet(const QString &value, Severity &) {
        if (IsKnownRuleSet(value)) return {};
        return ValidationText::tr("Unknown rule-set. Use a built-in name such as geosite-google, or an http(s) URL of a .srs or .json rule-set file.");
    }

    QString RuleChecks::OverrideAddress(const QString &value, Severity &) {
        if (value.startsWith(u'[')) {
            if (value.size() > 2 && value.endsWith(u']')) return Validation::Ip(withoutEnds(value));
            return ValidationText::tr("Write an IPv6 address as 2001:db8::1 or [2001:db8::1]; a port goes in override_port.");
        }
        if (Validation::Ip(value).isEmpty()) return {};
        if (endsWithPort(value)) return ValidationText::tr("Put the port in override_port and only the address here, such as 1.2.3.4 or example.com.");
        return Validation::Host(value);
    }

    QString RuleChecks::OverridePort(const QString &value, Severity &) {
        return value == "0"_L1 ? QString() : Validation::Port(value);
    }

    QString RuleChecks::Delay(const QString &value, Severity &) {
        return Validation::Duration(value);
    }

    QString RuleChecks::SpoofedHost(const QString &value, Severity &severity) {
        if (Validation::Ip(inBrackets(value) ? withoutEnds(value) : value).isEmpty()) {
            severity = Severity::Warning;
            return ValidationText::tr("An IP address sends no server name; use a host name such as www.example.com.");
        }
        if (endsWithPort(value)) return ValidationText::tr("Write only the host name, without a port.");
        return Validation::Host(value);
    }

    namespace {
        // The kinds of profiles that are programs or whole configs of their own, not a server in ours.
        bool standsAlone(Profile &profile) {
            if (!profile.outbound || profile.outbound->traits().isProgram || profile.outbound->traits().isWholeXrayConfig) return true;
            const auto custom = profile.type == "custom"_L1 ? profile.Custom() : nullptr;
            return custom && custom->type == Custom::CustomFullConfig;
        }

        QString checkHops(Profile &profile, const QString &name) {
            const auto chain = profile.Chain();
            if (!chain || chain->list.isEmpty()) return ValidationText::tr("The chain \"%1\" has no hops; pick another outbound.").arg(name);
            for (const int id : chain->list) {
                const auto hop = dataManager->profilesRepo->GetProfile(id);
                if (!hop || hop->type == "chain"_L1 || standsAlone(*hop))
                    return ValidationText::tr("Routing rules cannot use the chain \"%1\": a hop of it is missing, another chain, an extra core profile or a full config. Pick another outbound.").arg(name);
                if (hop->type == "autoselector"_L1)
                    return ValidationText::tr("Routing rules cannot use the chain \"%1\": it holds an auto selector, so it can only be started. Pick another outbound.").arg(name);
            }
            return {};
        }

        // The build would stop at such an outbound too, but without saying which rule it is of.
        QString checkOutbound(int id) {
            if (id == proxyID || id == directID || id == warpBypassID) return {};
            if (id < 0) return ValidationText::tr("Not a valid outbound; pick another one.");
            const auto profile = dataManager->profilesRepo->GetProfile(id);
            if (!profile || !profile->outbound) return ValidationText::tr("The outbound profile no longer exists; pick another one.");

            if (profile->outbound->traits().isWholeXrayConfig) {
                const auto group = dataManager->groupsRepo->GetGroup(profile->gid);
                if (!group || (group->front_proxy_id < 0 && group->landing_proxy_id < 0)) return {};
                return ValidationText::tr("An Xray full config used in a routing rule cannot have a group front or landing proxy.");
            }
            const auto name = profile->outbound->shownName();
            if (standsAlone(*profile)) return ValidationText::tr("Routing rules cannot use \"%1\": extra core profiles and full configs are not supported. Pick another outbound.").arg(name);
            if (profile->type == "autoselector"_L1)
                return ValidationText::tr("Autoselector profiles cannot be used as route rule outbound. They are inherently too heavy to be used as auxiliary outbounds.");
            return profile->type == "chain"_L1 ? checkHops(*profile, name) : QString();
        }
    }

    RuleIssue RouteRule::check_value(const QString &attr, const QString &raw) {
        const auto value = raw.trimmed();
        const auto *attribute = RouteRuleAttribute::find(attr);
        if (value.isEmpty() || !attribute) return {};

        auto severity = Severity::Error;
        QString message;
        if (attribute->check) {
            message = attribute->check(value, severity);
        } else if (!attribute->choices.isEmpty()) {
            auto valid = attribute->choices + attribute->alsoValid;
            valid.removeDuplicates();
            message = Validation::OneOf(value, valid);
        }
        if (message.isEmpty()) return {};
        return {severity, attr, message, is_list_attribute(attr) ? value : QString(), {}};
    }

    bool RouteRule::has_match_conditions() const {
        if (ip_is_private || source_ip_is_private) return true;
        return std::ranges::any_of(get_attributes(), [this](const QString &attr) {
            return is_match_attribute(attr) && get_input_type(attr) != trufalse && !is_attribute_at_default(*this, attr);
        });
    }

    bool RouteRule::setsRouteOption() const {
        return tls_fragment || tls_record_fragment || !isBlank(override_address) || !isBlank(tls_spoof) || override_port.trimmed().toInt() > 0;
    }

    bool RouteRule::build_skips() const {
        if (type != custom || has_match_conditions()) return false;
        const auto real = effective_action();
        if (real == "route-options"_L1) return !setsRouteOption();
        return real == "route"_L1 || real == "bypass"_L1 || real == "hijack-dns"_L1;
    }

    QList<RuleIssue> RouteRule::validate() const {
        if (type == endpointPreferredBy) return {}; // nothing on it is typed in

        QList<RuleIssue> found;
        const auto report = [&found](Severity severity, const QString &attr, const QString &message, const QString &related = {}) {
            found << RuleIssue{severity, attr, message, {}, related};
        };
        const auto real = effective_action();
        const auto isUsed = [&real](const QStringList &scope) { return scope.isEmpty() || scope.contains(real); };
        const auto attributes = get_attributes();

        for (const auto &attr : attributes) {
            if (attr == "outbound"_L1 || !isUsed(action_scope(attr))) continue;
            for (const auto &value : get_current_value_string(attr))
                if (auto issue = check_value(attr, value); !issue.message.isEmpty()) found << issue;
        }

        const bool routes = real == "route"_L1 || real == "bypass"_L1;
        if (routes)
            if (const auto problem = checkOutbound(outboundID); !problem.isEmpty()) report(Severity::Error, u"outbound"_s, problem);

        // The core has these conditions for a rule that only sets options.
        if (real == "route-options"_L1) {
            if (tls_fragment && tls_record_fragment)
                report(Severity::Error, u"tls_record_fragment"_s,
                       ValidationText::tr("A route-options rule cannot turn on both tls_fragment and tls_record_fragment; keep one, or use a route rule, which accepts both."),
                       u"tls_fragment"_s);
            // Without conditions too it is an empty rule, and those are not kept.
            if (!setsRouteOption() && has_match_conditions())
                report(Severity::Error, u"action"_s,
                       ValidationText::tr("A route-options rule must set at least one option: override_address, override_port, tls_fragment, tls_record_fragment or tls_spoof."));
        }

        if (isUsed(action_scope(u"tls_fragment"_s))) {
            if (!tls_fragment && !isBlank(tls_fragment_fallback_delay))
                report(Severity::Warning, u"tls_fragment_fallback_delay"_s, ValidationText::tr("Has no effect unless tls_fragment is on."), u"tls_fragment"_s);
            if (isBlank(tls_spoof) && !isBlank(tls_spoof_method))
                report(Severity::Warning, u"tls_spoof_method"_s, ValidationText::tr("Has no effect without a tls_spoof host name."), u"tls_spoof"_s);
        }
        if (real == "reject"_L1 && no_drop && rejectMethod.trimmed().compare("drop"_L1, Qt::CaseInsensitive) == 0)
            report(Severity::Warning, u"no_drop"_s, ValidationText::tr("Has no effect with the drop method."), u"method"_s);

        for (const auto &attr : attributes) {
            const auto scope = action_scope(attr);
            if (isUsed(scope) || is_attribute_at_default(*this, attr)) continue;
            if (attr == "outbound"_L1 && action == "route"_L1) continue; // it is what makes this action out of the route
            report(Severity::Warning, attr, ValidationText::tr("A %1 rule ignores it; it applies only to these actions: %2.").arg(real, scope.join(u", "_s)), u"action"_s);
        }

        if (type == custom && (routes || real == "reject"_L1) && !has_match_conditions())
            report(Severity::Warning, u"action"_s, ValidationText::tr("This rule has no match conditions, so it matches all traffic."));
        return found;
    }
}
