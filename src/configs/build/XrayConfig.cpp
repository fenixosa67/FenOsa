// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/build/XrayConfig.h"

#include <QSet>

#include "include/base/Json.h"
#include "include/database/DatabaseManager.h"

namespace Configs::Building {
    using namespace Qt::StringLiterals;

    namespace {
        QString tagOf(const QJsonValue &item) { return item.toObject().value("tag"_L1).toString(); }

        // The first tag that both lists use.
        QString sharedTag(const QJsonArray &ours, const QJsonArray &theirs) {
            QSet<QString> taken;
            for (const auto &item: theirs) taken.insert(tagOf(item));
            for (const auto &item: ours) {
                if (const auto tag = tagOf(item); taken.contains(tag)) return tag;
            }
            return {};
        }

        // Balancers and observatories pick outbounds by the beginning of the tag. The list may also be
        // one string with commas.
        QStringList tagBeginnings(const QJsonObject &config) {
            QStringList beginnings;
            const auto collect = [&](const QJsonValue &list) {
                if (list.isString()) beginnings.append(list.toString().split(u','));
                for (const auto &item: list.toArray()) {
                    if (item.isString()) beginnings.append(item.toString());
                }
            };
            for (const auto &balancer: config.value("routing"_L1).toObject().value("balancers"_L1).toArray()) {
                collect(balancer.toObject().value("selector"_L1));
            }
            for (const auto key: {"observatory"_L1, "burstObservatory"_L1}) {
                collect(config.value(key).toObject().value("subjectSelector"_L1));
            }
            return beginnings;
        }

        QString addTo(QJsonObject &config, const QJsonArray &inbounds, const QJsonArray &outbounds, QJsonArray rules) {
            auto allInbounds = config.value("inbounds"_L1).toArray();
            auto allOutbounds = config.value("outbounds"_L1).toArray();

            auto shared = sharedTag(inbounds, allInbounds);
            if (shared.isEmpty()) shared = sharedTag(outbounds, allOutbounds);
            if (!shared.isEmpty()) {
                return QObject::tr("The custom Xray config uses the tag \"%1\", which FenOsa also generates for another Xray profile; rename it in the custom config").arg(shared);
            }
            const auto beginnings = tagBeginnings(config);
            for (const auto &outbound: outbounds) {
                const auto tag = tagOf(outbound);
                for (const auto &beginning: beginnings) {
                    if (!tag.startsWith(beginning)) continue;
                    return QObject::tr("The custom Xray config's selector \"%1\" also matches \"%2\", which FenOsa generates for another Xray profile; make the selector more specific in the custom config").arg(beginning, tag);
                }
            }

            // Their first outbound stays the default one. Our rules go first, they are only about our
            // own listeners.
            AppendAll(allInbounds, inbounds);
            AppendAll(allOutbounds, outbounds);
            auto routing = config.value("routing"_L1).toObject();
            if (!config.contains("routing"_L1)) routing.insert("domainStrategy"_L1, u"AsIs"_s);
            AppendAll(rules, routing.value("rules"_L1).toArray());
            routing.insert("rules"_L1, rules);
            config.insert("inbounds"_L1, allInbounds);
            config.insert("outbounds"_L1, allOutbounds);
            config.insert("routing"_L1, routing);
            return {};
        }
    } // namespace

    QString WriteXray(Draft &draft) {
        if (draft.xrayOutbounds.isEmpty()) return {};
        auto &result = *draft.result;
        result.isXrayNeeded = true;
        const auto inbounds = draft.bridges.xrayInbounds();
        const auto rules = draft.bridges.xrayRules();
        if (!result.xrayConfig.isEmpty()) return addTo(result.xrayConfig, inbounds, draft.xrayOutbounds, rules);

        const auto &level = Settings().xray_log_level;
        result.xrayConfig = {
            // An empty path lets the list of connections through to the log.
            {"log"_L1, QJsonObject{{"loglevel"_L1, level}, {"access"_L1, level == "info"_L1 ? QString() : u"none"_s}}},
            {"inbounds"_L1, inbounds},
            {"outbounds"_L1, draft.xrayOutbounds},
            {"routing"_L1, QJsonObject{{"domainStrategy"_L1, u"AsIs"_s}, {"rules"_L1, rules}}},
        };
        return {};
    }
} // namespace Configs::Building
