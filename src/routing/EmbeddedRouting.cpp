// FenOsa · 2026-12-23 · GPL-3.0
#include "include/routing/EmbeddedRouting.h"

#include "include/routing/ServerVariants.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

#include <optional>

namespace Routing {
    namespace {
        // One for each server, or a single one.
        QJsonArray xrayConfigsIn(const QByteArray &body) {
            auto document = QJsonDocument::fromJson(body);
            if (document.isNull()) document = QJsonDocument::fromJson(QByteArray::fromBase64(body));
            return document.isArray() ? document.array() : QJsonArray{document.object()};
        }

        // What Happ calls that which an outbound does; empty for one that we do not know.
        QString happActionOf(const QString &protocol) {
            static const QHash<QString, QString> actions{
                {QStringLiteral("freedom"), QStringLiteral("Direct")}, {QStringLiteral("blackhole"), QStringLiteral("Block")},
                {QStringLiteral("vless"), QStringLiteral("Proxy")},    {QStringLiteral("vmess"), QStringLiteral("Proxy")},
                {QStringLiteral("shadowsocks"), QStringLiteral("Proxy")}, {QStringLiteral("trojan"), QStringLiteral("Proxy")},
                {QStringLiteral("socks"), QStringLiteral("Proxy")},    {QStringLiteral("http"), QStringLiteral("Proxy")},
                {QStringLiteral("wireguard"), QStringLiteral("Proxy")},
            };
            return actions.value(protocol);
        }

        QHash<QString, QString> actionsByTag(const QJsonArray &outbounds) {
            QHash<QString, QString> actions;
            for (const auto &item : outbounds) {
                const auto outbound = item.toObject();
                const auto tag = outbound[QLatin1String("tag")].toString();
                const auto action = happActionOf(outbound[QLatin1String("protocol")].toString());
                if (!tag.isEmpty() && !action.isEmpty()) actions[tag] = action;
            }
            return actions;
        }

        struct ListedRule {
            QString list; // of Happ: "DirectSites", "BlockIp"
            QJsonArray entries;
        };

        // A rule that also asks for a port, a protocol or an inbound holds for less than its list would, so it must not become one.
        std::optional<ListedRule> asListedRule(QJsonObject rule, const QString &action) {
            const auto type = rule.take(QLatin1String("type"));
            if (!type.isUndefined() && type.toString() != QLatin1String("field")) return std::nullopt;
            rule.remove(QLatin1String("outboundTag"));
            rule.remove(QLatin1String("ruleTag"));
            if (rule.size() != 1) return std::nullopt;
            const auto condition = rule.constBegin().key();
            const bool addresses = condition == QLatin1String("ip");
            if (!addresses && condition != QLatin1String("domain")) return std::nullopt;
            const auto entries = rule.constBegin().value().toArray();
            if (entries.isEmpty()) return std::nullopt;
            return ListedRule{action + (addresses ? QLatin1String("Ip") : QLatin1String("Sites")), entries};
        }

        // The rules of one config as Happ would write them; empty when it has none for us. No value when an action comes back after
        // another one: Happ looks at all entries of an action at once, so the order would get lost.
        std::optional<QJsonObject> happFormOf(const QJsonObject &config) {
            const auto actions = actionsByTag(config[QLatin1String("outbounds")].toArray());
            QStringList order;
            QHash<QString, QJsonArray> lists;
            for (const auto &item : config[QLatin1String("routing")][QLatin1String("rules")].toArray()) {
                const auto rule = item.toObject();
                const auto action = actions.value(rule[QLatin1String("outboundTag")].toString());
                const auto listed = action.isEmpty() ? std::nullopt : asListedRule(rule, action);
                if (!listed) continue;
                if (order.isEmpty() || order.last() != action) {
                    if (order.contains(action)) return std::nullopt;
                    order << action;
                }
                auto &list = lists[listed->list];
                for (const auto &entry : listed->entries)
                    if (entry.isString()) list.append(entry);
            }
            QJsonObject form;
            for (auto list = lists.cbegin(); list != lists.cend(); ++list) form[list.key()] = list.value();
            if (!order.isEmpty()) form[QLatin1String("RouteOrder")] = QJsonArray::fromStringList(order);
            return form;
        }
    }

    QString EmbeddedRouting(const QByteArray &body) {
        ServerVariants found;
        QHash<QByteArray, int> places; // of the variants, by their JSON
        for (const auto &item : xrayConfigsIn(body)) {
            const auto config = item.toObject();
            const auto form = happFormOf(config);
            if (!form) return {};
            const auto text = QJsonDocument(*form).toJson(QJsonDocument::Compact);
            auto place = places.constFind(text);
            if (place == places.constEnd()) {
                place = places.insert(text, static_cast<int>(found.variants.size()));
                found.variants << *form;
            }
            found.servers << ServerVariants::Server{config[QLatin1String("remarks")].toString().trimmed(), *place};
        }
        if (found.variants.size() > 1) return found.toText();
        const bool none = found.variants.isEmpty() || found.variants.first().isEmpty();
        return none ? QString() : QString::fromUtf8(places.constBegin().key());
    }
}
