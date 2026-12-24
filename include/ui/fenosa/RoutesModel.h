// FenOsa · 2026-12-21 · GPL-3.0
#pragma once

#include "include/database/entities/RouteProfile.h"

#include <algorithm>
#include <QHostAddress>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

namespace FenosaRouting {
    struct Entry {
        QString attr;
        QString value;
        bool enabled = true;

        QString key() const { return attr + ':' + value; }
    };

    // An IP with a bad prefix must never turn into a single-host rule via URL parsing.
    inline Entry site(const QString &input, bool exact) {
        const auto text = input.trimmed();
        if (text.isEmpty() || text.contains(QRegularExpression("\\s"))) return {};
        if (Validation::Ip(text).isEmpty()) return {"ip_cidr", QHostAddress(text).toString()};
        if (!text.contains("://") && text.contains('/') && Validation::Ip(text.section('/', 0, 0)).isEmpty()) {
            if (!Validation::Cidr(text).isEmpty()) return {};
            const auto [address, bits] = QHostAddress::parseSubnet(text);
            if (bits < 0 || bits == 0) return {}; // All traffic has its own mode.
            return {"ip_cidr", address.toString() + '/' + QString::number(bits)};
        }

        const QUrl url(text.contains("://") ? text : "https://" + text, QUrl::StrictMode);
        if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http") ||
            !url.userInfo().isEmpty() || url.host().isEmpty()) return {};
        QString host = url.host();
        if (host.endsWith('.')) host.chop(1);
        if (Validation::Ip(host).isEmpty()) return {"ip_cidr", QHostAddress(host).toString()};
        const auto ace = QString::fromLatin1(QUrl::toAce(host)).toLower();
        static const QRegularExpression label("^[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?$");
        static const QRegularExpression onlyNumbers("^[0-9.]+$");
        if (!ace.contains('.') || ace.size() > 253 || onlyNumbers.match(ace).hasMatch()) return {};
        for (const auto &part : ace.split('.')) {
            if (!label.match(part).hasMatch()) return {};
        }
        return {exact ? "domain" : "domain_suffix", ace};
    }

    // One rule per field and state. Mixing process and destination fields inside one
    // rule would require BOTH to match. Unmatched traffic uses defaultOutboundID.
    inline QString ruleName(const Entry &entry, bool direct) {
        return "FenOsa / " + entry.attr + (direct ? " / direct" : "") + (entry.enabled ? "" : " / off");
    }

    // Rules that came from elsewhere, or were changed there, are left alone. A name does not make a rule ours.
    inline QString ownedField(Configs::RouteRule &rule) {
        if (rule.type != Configs::custom || rule.remote ||
            (rule.outboundID != Configs::proxyID && rule.outboundID != Configs::directID) ||
            rule.action != "route" || !rule.name.startsWith("FenOsa / ")) return {};
        const QString field = rule.name.section(" / ", 1, 1);
        static const QSet<QString> fields = {
            "domain", "domain_suffix", "ip_cidr", "process_name", "process_path", "process_path_regex"
        };
        if (!fields.contains(field) || rule.name != ruleName({field, {}, !rule.disabled}, rule.outboundID == Configs::directID)) return {};
        const auto json = rule.get_rule_json();
        return json.size() == 3 && json.contains(field) ? field : QString();
    }

    inline QList<Entry> entries(const Configs::RouteProfile &profile, bool apps, bool direct = false) {
        QList<Entry> result;
        for (const auto &rule : profile.Rules) {
            const auto field = ownedField(*rule);
            if ((rule->outboundID == Configs::directID) != direct || field.isEmpty() || field.startsWith("process_") != apps) continue;
            for (const auto &value : rule->get_current_value_string(field))
                result.append({field, value, !rule->disabled});
        }
        return result;
    }

    // The caller works on a deep copy. Reject a name collision instead of
    // extending a rule whose conditions have been changed in the full editor.
    inline bool append(Configs::RouteProfile &profile, const QList<Entry> &items, bool direct) {
        QMap<QString, QStringList> groups;
        for (const auto &item : items) groups[ruleName(item, direct)] << item.value;
        for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
            const auto attr = it.key().section(" / ", 1, 1);
            std::shared_ptr<Configs::RouteRule> target;
            for (const auto &rule : std::as_const(profile.Rules)) {
                if (rule->name != it.key()) continue;
                if (ownedField(*rule) != attr || target) return false;
                target = rule;
            }
            if (!target) {
                target = std::make_shared<Configs::RouteRule>();
                target->name = it.key();
                target->outboundID = direct ? Configs::directID : Configs::proxyID;
                target->disabled = it.key().endsWith(" / off");
                // Personal exceptions precede personal VPN rules, independent of creation order.
                auto pos = profile.Rules.end();
                if (direct) {
                    pos = std::find_if(profile.Rules.begin(), profile.Rules.end(), [](const auto &rule) {
                        return rule->outboundID == Configs::proxyID && !ownedField(*rule).isEmpty();
                    });
                }
                profile.Rules.insert(pos, target);
            }
            auto values = target->get_current_value_string(attr);
            values.append(it.value());
            values.removeDuplicates();
            target->set_field_value(attr, values);
        }
        return true;
    }

    inline bool remove(Configs::RouteProfile &profile, const Entry &item, bool direct) {
        for (qsizetype i = 0; i < profile.Rules.size(); ++i) {
            auto &rule = profile.Rules[i];
            if (rule->name != ruleName(item, direct) || ownedField(*rule) != item.attr) continue;
            auto values = rule->get_current_value_string(item.attr);
            if (!values.removeAll(item.value)) return false;
            if (values.isEmpty()) profile.Rules.removeAt(i);
            else rule->set_field_value(item.attr, values);
            return true;
        }
        return false;
    }
}
