// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/build/DnsRules.h"

#include "include/configs/build/Tags.h"

namespace Configs::Building {
    using namespace Qt::StringLiterals;

    namespace {
        using Fields = std::initializer_list<std::pair<QLatin1StringView, QJsonValue>>;

        QJsonObject joined(QJsonObject conditions, const Fields &fields) {
            for (const auto &[key, value]: fields) conditions.insert(key, value);
            return conditions;
        }
    } // namespace

    DnsRole::DnsRole(const QString &tag, qsizetype serverCount, bool isWithoutIPv6)
        : tag(tag), servers(tag), isWithoutIPv6(isWithoutIPv6) {
        for (int i = 1; i < serverCount; ++i) servers.append(Tag::hop(tag, i));
    }

    DnsRole DnsRole::withIPv6() const {
        auto role = *this;
        role.isWithoutIPv6 = false;
        return role;
    }

    void DnsRules::send(Place place, const QJsonObject &conditions, const DnsRole &role) {
        const auto put = [&](const Fields &fields) { add(place, joined(conditions, fields)); };

        // An empty answer rather than no rule: the query would go on to the rules below and reach a
        // server it is not meant for.
        if (role.isWithoutIPv6) put({{"query_type"_L1, QJsonArray{u"AAAA"_s}}, {"action"_L1, u"predefined"_s}});

        if (role.servers.size() < 2) {
            put({{"action"_L1, u"route"_s}, {"server"_L1, role.tag}});
            return;
        }

        // First every server is asked, only then come the rules that wait: a waiting rule holds back
        // each question that stands after it.
        const auto race = u"race%1-"_s.arg(races_++);
        for (qsizetype i = 0; i < role.servers.size(); ++i) {
            put({{"action"_L1, u"evaluate"_s},
                 {"server"_L1, role.servers.at(i)},
                 {"tag"_L1, race + QString::number(i)}});
        }
        // An address beats "no such site", whoever says it.
        for (const auto &answer: {u"NOERROR"_s, u"NXDOMAIN"_s}) {
            for (qsizetype i = 0; i < role.servers.size(); ++i) {
                add(place, {{"match_response"_L1, race + QString::number(i)},
                            {"response_rcode"_L1, answer},
                            {"action"_L1, u"respond"_s},
                            {"race"_L1, true}});
            }
        }
        // Nobody knew. Without this the query would go on to the rules below, too.
        put({{"action"_L1, u"predefined"_s}, {"rcode"_L1, u"SERVFAIL"_s}});
    }

    void DnsRules::sendSites(Place place, const Selectors &selectors, const DnsRole &role, const QJsonObject &conditions) {
        // Two rules: inside one, a rule set and a site would both have to match.
        if (!selectors.ruleSets.isEmpty()) {
            send(place, joined(conditions, {{"rule_set"_L1, selectors.ruleSets}}), role);
        }
        if (selectors.hasInline()) {
            send(place, joined(conditions, {{"domain"_L1, selectors.domains},
                                            {"domain_suffix"_L1, selectors.suffixes},
                                            {"domain_keyword"_L1, selectors.keywords},
                                            {"domain_regex"_L1, selectors.regexes}}),
                 role);
        }
    }

    QJsonArray DnsRules::all() const {
        auto rules = first_;
        for (const auto &rule: then_) rules.append(rule);
        return rules;
    }
} // namespace Configs::Building
