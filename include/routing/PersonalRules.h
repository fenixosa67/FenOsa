// FenOsa · 2026-12-24 · GPL-3.0
#pragma once

#include "include/configs/ProcessRules.h"
#include "include/database/entities/RouteRule.h"

#include <QJsonArray>
#include <QList>
#include <QSet>

#include <algorithm>
#include <memory>

// The lists of the pages «Через VPN» and «Без VPN» among the rules of a routing profile.
namespace FenosaRouting {
    using Rules = QList<std::shared_ptr<Configs::RouteRule>>;

    // One rule per field and state. Mixing process and destination fields inside one
    // rule would require BOTH to match. Unmatched traffic uses defaultOutboundID.
    inline QString ruleName(const QString &field, bool enabled, bool direct) {
        return "FenOsa / " + field + (direct ? " / direct" : "") + (enabled ? "" : " / off");
    }

    // Rules that came from elsewhere, or were changed there, are left alone. A name does not make a rule ours.
    inline QString ownedField(const Configs::RouteRule &rule) {
        if (rule.type != Configs::custom || rule.remote ||
            (rule.outboundID != Configs::proxyID && rule.outboundID != Configs::directID) ||
            rule.action != "route" || !rule.name.startsWith("FenOsa / ")) return {};
        const QString field = rule.name.section(" / ", 1, 1);
        static const QSet<QString> fields = {
            "domain", "domain_suffix", "ip_cidr", "process_name", "process_path", "process_path_regex"
        };
        if (!fields.contains(field) || rule.name != ruleName(field, !rule.disabled, rule.outboundID == Configs::directID)) return {};
        const auto json = rule.get_rule_json();
        return json.size() == 3 && json.contains(field) ? field : QString();
    }

    inline bool isBypass(const Configs::RouteRule &rule) { return rule.outboundID == Configs::directID && !ownedField(rule).isEmpty(); }

    // The places of the rules in the order that they work in. What the user has put on «Без VPN» comes before every rule that
    // decides where a connection goes, also before those of a provider. Rules that only prepare a connection stay ahead of it.
    inline QList<qsizetype> workingOrder(const Rules &rules) {
        QList<qsizetype> bypass, order;
        for (qsizetype i = 0; i < rules.size(); ++i) {
            if (isBypass(*rules.at(i))) bypass << i;
        }
        bool isPlaced = false;
        for (qsizetype i = 0; i < rules.size(); ++i) {
            if (bypass.contains(i)) continue;
            const auto action = rules.at(i)->effective_action();
            if (!isPlaced && (action == "route" || action == "bypass" || action == "reject")) {
                order << bypass;
                isPlaced = true;
            }
            order << i;
        }
        if (!isPlaced) order << bypass;
        return order;
    }

    // The program as the core has to look for it on Windows and on a Mac, where capital letters do not make another file. A Mac also
    // runs an app that was opened right after its download from a hidden folder of its own, under the same bundle.
    inline QString programPattern(const QString &value, bool isPath) {
        using Configs::ProcessRules::QuoteMeta;
        if (!isPath) return R"((?i)(?:^|[\\/]))" + QuoteMeta(value) + '$';
        const auto bundleEnd = value.startsWith('/') ? value.indexOf(".app/", 0, Qt::CaseInsensitive) : -1;
        const auto bundle = bundleEnd < 0 ? -1 : value.lastIndexOf('/', bundleEnd);
        if (bundle < 0) return "(?i)^" + QuoteMeta(value) + '$';
        const auto inside = QuoteMeta(value.mid(bundle));
        const auto folder = value.left(bundle);
        if (folder.contains("/AppTranslocation/")) return "(?i)" + inside + '$';
        return "(?i)^(?:" + QuoteMeta(folder) + "|/private/var/folders/.+/AppTranslocation/[^/]+/d)" + inside + '$';
    }

    // The same rule for any spelling. Empty when the rule names no program, or in a way that already leaves it open.
    inline QJsonObject withAnySpelling(QJsonObject rule) {
        const bool isPath = rule.contains("process_path");
        if (isPath == rule.contains("process_name") || rule.contains("process_path_regex") || rule.contains("invert")) return {};
        const auto named = rule.take(isPath ? QStringLiteral("process_path") : QStringLiteral("process_name"));
        QJsonArray patterns;
        for (const auto &one : named.isArray() ? named.toArray() : QJsonArray{named}) {
            if (const auto text = one.toString(); !text.isEmpty()) patterns << programPattern(text, isPath);
        }
        if (patterns.isEmpty()) return {};
        rule.insert("process_path_regex", patterns);
        return rule;
    }
}
