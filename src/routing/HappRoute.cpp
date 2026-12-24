// FenOsa · 2026-12-23 · GPL-3.0
#include "include/routing/HappRoute.h"

#include <QHash>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <iterator>

namespace Routing {
    namespace {
        // Two lists for one action, and the word that RouteOrder has for it.
        struct HappSection {
            Configs::simpleAction action;
            QLatin1String word;
            QLatin1String sites;
            QLatin1String addresses;
            QLatin1String privateRule;
        };

        // Also the order of those that RouteOrder leaves out.
        constexpr HappSection happSections[] = {
            {Configs::block, QLatin1String("block"), QLatin1String("BlockSites"), QLatin1String("BlockIp"), QLatin1String("Private IP Block")},
            {Configs::proxy, QLatin1String("proxy"), QLatin1String("ProxySites"), QLatin1String("ProxyIp"), QLatin1String("Private IP Proxy")},
            {Configs::bypass, QLatin1String("direct"), QLatin1String("DirectSites"), QLatin1String("DirectIp"), QLatin1String("Private IP Bypass")},
        };

        // How an entry "prefix:value" is written in a simple rule.
        struct HappPrefix {
            QLatin1String prefix;
            QLatin1String line;
            bool anyCase = true;
        };

        constexpr HappPrefix happPrefixes[] = {
            {QLatin1String("domain"), QLatin1String("suffix:")},
            {QLatin1String("full"), QLatin1String("domain:")},
            {QLatin1String("keyword"), QLatin1String("keyword:")},
            {QLatin1String("regexp"), QLatin1String("regex:"), false}, // \D is not \d
            {QLatin1String("geosite"), QLatin1String("ruleset:geosite-")},
            {QLatin1String("geoip"), QLatin1String("ruleset:geoip-")},
        };

        // Providers write the keys in any letter case. Of several that differ in nothing else the first one counts.
        class HappFields {
        public:
            explicit HappFields(const QJsonObject &json) {
                for (auto field = json.begin(); field != json.end(); ++field) {
                    const auto key = field.key().toCaseFolded();
                    if (!fields.contains(key)) fields.insert(key, field.value());
                }
            }

            [[nodiscard]] QJsonValue operator[](QLatin1String key) const {
                return fields.value(QString(key).toCaseFolded(), QJsonValue(QJsonValue::Undefined));
            }

            // Whether there is anything to tell the format by.
            [[nodiscard]] bool areHapp() const {
                const auto has = [this](QLatin1String key) { return !(*this)[key].isUndefined(); };
                return has(QLatin1String("Name")) || has(QLatin1String("GlobalProxy")) ||
                       std::any_of(std::begin(happSections), std::end(happSections), [&has](const HappSection &section) {
                           return has(section.sites) || has(section.addresses);
                       });
            }

        private:
            QHash<QString, QJsonValue> fields;
        };

        QStringList textsOfHappArray(const QJsonArray &array) {
            QStringList texts;
            for (const auto &item : array)
                if (item.isString()) texts << item.toString();
            return texts;
        }

        // An array, or one text with commas.
        QStringList happEntries(const QJsonValue &list) {
            return list.isArray() ? textsOfHappArray(list.toArray()) : list.toString().split(u',', Qt::SkipEmptyParts);
        }

        QList<HappSection> happSectionsInOrder(const QJsonValue &order) {
            static const QRegularExpression notLetters(QStringLiteral("[^A-Za-z]+"));
            const auto words = order.isArray() ? textsOfHappArray(order.toArray()) : order.toString().split(notLetters, Qt::SkipEmptyParts);
            QList<HappSection> rest(std::begin(happSections), std::end(happSections));
            QList<HappSection> ordered;
            for (const auto &word : words) {
                const auto named = std::find_if(rest.begin(), rest.end(), [name = word.trimmed()](const HappSection &section) {
                    return name.compare(section.word, Qt::CaseInsensitive) == 0;
                });
                if (named == rest.end()) continue;
                ordered << *named;
                rest.erase(named);
            }
            return ordered + rest;
        }

        bool isAddressOrNetwork(const QString &text) {
            // Qt would take a bare number for an address as well.
            if (!text.contains(u'.') && !text.contains(u':')) return false;
            if (!QHostAddress(text).isNull()) return true;
            return text.contains(u'/') && !QHostAddress::parseSubnet(text).first.isNull();
        }

        // What the entries of one section come to.
        struct HappLines {
            QStringList lines; // of simple rules
            bool privateAddresses = false;
            int unknown = 0;

            void add(const QString &raw, bool amongAddresses) {
                const auto entry = raw.trimmed();
                if (entry.isEmpty()) return;
                if (entry.startsWith(u'!') || entry.contains(u'@')) { // "all but this" and "only this part" have no counterpart
                    ++unknown;
                } else if (isAddressOrNetwork(entry)) {
                    lines << QStringLiteral("ip:") + entry;
                } else if (const auto colon = entry.indexOf(u':'); colon >= 0) {
                    addPrefixed(entry.first(colon).trimmed().toLower(), entry.sliced(colon + 1).trimmed());
                } else if (amongAddresses) {
                    ++unknown;
                } else {
                    lines << QStringLiteral("keyword:") + entry.toLower();
                }
            }

        private:
            void addPrefixed(const QString &prefix, const QString &value) {
                const auto known = std::find_if(std::begin(happPrefixes), std::end(happPrefixes),
                                                [&prefix](const HappPrefix &one) { return prefix == one.prefix; });
                if (known == std::end(happPrefixes) || value.isEmpty()) ++unknown;
                else if (prefix == QLatin1String("geoip") && value.compare(QLatin1String("private"), Qt::CaseInsensitive) == 0)
                    privateAddresses = true;
                else lines << known->line + (known->anyCase ? value.toLower() : value);
            }
        };

        // Simple rules have no line for the private networks, so these get a rule of their own.
        std::shared_ptr<Configs::RouteRule> privateNetworksRule(const HappSection &section) {
            auto rule = std::make_shared<Configs::RouteRule>();
            rule->name = section.privateRule;
            rule->ip_is_private = true;
            if (section.action == Configs::block) rule->action = QStringLiteral("reject");
            else rule->outboundID = section.action == Configs::proxy ? Configs::proxyID : Configs::directID;
            return rule;
        }

        void addHappSection(RouteReading &reading, const HappSection &section, const HappFields &fields) {
            HappLines found;
            for (const auto &entry : happEntries(fields[section.sites])) found.add(entry, false);
            for (const auto &entry : happEntries(fields[section.addresses])) found.add(entry, true);
            reading.skipped += found.unknown;
            if (found.privateAddresses) {
                reading.profile->Rules << privateNetworksRule(section);
                ++reading.taken;
            }
            for (const auto &line : found.lines) {
                if (reading.profile->AppendSimpleRule(line, {section.action})) ++reading.taken;
                else ++reading.skipped;
            }
        }

        // What no list mentions goes through the proxy unless the profile says otherwise.
        bool isGlobalProxy(const QJsonValue &value) {
            if (value.isBool()) return value.toBool();
            return value.toString().trimmed().compare(QLatin1String("false"), Qt::CaseInsensitive) != 0;
        }
    }

    RouteReading ReadHappRoute(const QJsonObject &json) {
        RouteReading reading;
        const HappFields fields(json);
        if (!fields.areHapp()) {
            reading.error = QObject::tr("the routing profile is not in the Happ format");
            return reading;
        }
        reading.profile = std::make_shared<Configs::RouteProfile>();
        reading.profile->name = fields[QLatin1String("Name")].toString().trimmed();
        reading.profile->defaultOutboundID = isGlobalProxy(fields[QLatin1String("GlobalProxy")]) ? Configs::proxyID : Configs::directID;
        for (const auto &section : happSectionsInOrder(fields[QLatin1String("RouteOrder")])) addHappSection(reading, section, fields);
        return reading;
    }
}
