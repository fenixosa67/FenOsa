// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/RouteRule.h"

#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/RuleAttributes.h"

#include <QJsonArray>

#include <optional>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        std::optional<QString> nameOfServer(int id) {
            const auto profile = dataManager->profilesRepo->GetProfile(id);
            if (!profile || !profile->outbound) return std::nullopt;
            return profile->outbound->shownName();
        }

        // Undefined when there is nothing to write.
        QJsonValue jsonOf(const RouteRuleAttribute &attribute, const RouteRule &rule, bool forView) {
            // Spaces around a value would get into the core, and old profiles have them.
            const auto write = [&](const QString &raw) {
                const auto text = raw.trimmed();
                if (text.isEmpty()) return QJsonValue(QJsonValue::Undefined);
                return attribute.write ? attribute.write(text, forView) : QJsonValue(text);
            };
            if (const auto *flag = attribute.field<bool>(rule)) return *flag ? QJsonValue(true) : QJsonValue(QJsonValue::Undefined);
            if (const auto *text = attribute.field<QString>(rule)) return write(*text);

            QJsonArray items;
            if (const auto *list = attribute.field<QStringList>(rule))
                for (const auto &item : *list)
                    if (const auto value = write(item); !value.isUndefined()) items << value;
            return items.isEmpty() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(items);
        }

        bool isProcessList(int type) {
            const auto *simple = SimpleTypeOf(type);
            return simple && simple->kind != SimpleKind::Address;
        }
    }

    QString RouteRule::effective_action() const {
        if (action == "route"_L1 && outboundID == blockID) return u"reject"_s;
        if (action == "route"_L1 && outboundID == hijackDnsID) return u"hijack-dns"_s;
        return action;
    }

    QJsonObject RouteRule::get_rule_json(bool forView, const QString &outboundTag) const {
        // Only the endpoint itself knows what it takes.
        if (type == endpointPreferredBy) {
            const auto endpoint = forView ? nameOfServer(outboundID).value_or(QString()) : outboundTag;
            if (endpoint.isEmpty()) return {};
            return {{"preferred_by", QJsonArray{endpoint}}, {"action", "route"}, {"outbound", endpoint}};
        }

        const auto real = effective_action();
        QJsonObject json{{"action", real}};
        for (const auto &attribute : attribute_table()) {
            if (!attribute.scope.isEmpty() && !attribute.scope.contains(real)) continue;
            if (!attribute.needs.isEmpty() && !json.contains(attribute.needs)) continue;
            if (const auto value = jsonOf(attribute, *this, forView); !value.isUndefined()) json[attribute.name] = value;
        }
        if (json.value("method"_L1) == "drop"_L1) json.remove("no_drop"_L1); // the core refuses the two together

        if (real != "route"_L1 && real != "bypass"_L1) return json;
        if (!forView) {
            json["outbound"_L1] = outboundTag.isEmpty() ? QJsonValue(outboundID) : QJsonValue(outboundTag);
        } else if (outboundID == proxyID || outboundID == directID || outboundID == warpBypassID) {
            json["outbound"_L1] = outboundIDToString(outboundID);
        } else if (const auto server = nameOfServer(outboundID)) {
            json["outbound"_L1] = *server;
        } else {
            LogForUser(u"The outbound described in the rule chain is missing, maybe your data is corrupted"_s);
            return {};
        }
        return json;
    }

    QJsonObject RouteRule::to_share_json() const {
        QJsonObject json;
        if (type == endpointPreferredBy) {
            json["outbound"_L1] = outboundID; // the profile is shared with its endpoints, and they are found by the number
        } else {
            json = get_rule_json(true);
            if (json.isEmpty()) return json;
            if (disabled) json["disabled"_L1] = true;
        }
        json["name"_L1] = name;
        json["type"_L1] = ruleTypeToToken(type);
        return json;
    }

    bool RouteRule::canEditAttr(const QString &attr) const {
        static const QStringList ofAddresses{u"domain"_s, u"domain_suffix"_s, u"domain_keyword"_s, u"domain_regex"_s, u"rule_set"_s, u"ip_cidr"_s};
        static const QStringList ofProcesses{u"process_name"_s, u"process_path"_s};
        if (type == endpointPreferredBy) return false;
        if (type == custom) return true;
        return (isProcessList(type) ? ofProcesses : ofAddresses).contains(attr);
    }

    bool RouteRule::isEmpty() const {
        if (type == endpointPreferredBy) return false;
        if (type != custom)
            return isProcessList(type) ? process_name.isEmpty() && process_path.isEmpty()
                                       : domain.isEmpty() && domain_suffix.isEmpty() && domain_keyword.isEmpty() && domain_regex.isEmpty() && rule_set.isEmpty() && ip_cidr.isEmpty();
        // The other actions are something even without conditions.
        const auto real = effective_action();
        return (real == "route-options"_L1 || real == "hijack-dns"_L1) && get_rule_json().size() < 2;
    }
}
