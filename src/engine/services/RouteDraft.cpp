// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/RouteDraft.h"

#include "include/base/Json.h"
#include "include/configs/generate.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/RouteProfile.h"
#include "include/engine/services/FieldReader.h"
#include "include/engine/services/RuleJson.h"
#include "include/engine/services/ServiceAnswers.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <iterator>
#include <utility>

using namespace Qt::StringLiterals;

namespace Engine {
    namespace {
        struct SimpleList {
            QLatin1StringView key;
            Configs::simpleAction action;
        };
        constexpr SimpleList simpleLists[] = {
            {"proxy"_L1, Configs::proxy},
            {"direct"_L1, Configs::bypass},
            {"block"_L1, Configs::block},
            {"warp_bypass"_L1, Configs::warpBypass},
        };

        // A file:// address would let a remote client read files of this computer.
        bool isRemoteAddress(const QString &text) {
            const QUrl url(text, QUrl::StrictMode);
            const auto scheme = url.scheme().toLower();
            return url.isValid() && !url.host().isEmpty() && (scheme == "http"_L1 || scheme == "https"_L1);
        }

        QString shortened(const QString &value) {
            constexpr int longest = 60;
            return value.size() > longest ? value.left(longest - 1) + QChar(0x2026) : value;
        }

        QString describe(qsizetype number, const Configs::RouteRule &rule, const Configs::RuleIssue &issue) {
            const auto what = issue.value.isEmpty() ? issue.attr : u"%1 (\"%2\")"_s.arg(issue.attr, shortened(issue.value));
            return u"Rule %1 (%2): %3: %4"_s.arg(QString::number(number), rule.name, what, issue.message);
        }

        QString freeName(const QString &wanted, const QSet<QString> &taken) {
            const bool isBlank = wanted.trimmed().isEmpty();
            auto name = isBlank ? u"rule_1"_s : wanted;
            for (int n = 2; taken.contains(name); ++n) name = isBlank ? u"rule_%1"_s.arg(n) : u"%1 (%2)"_s.arg(wanted, QString::number(n));
            return name;
        }
    }

    RouteDraft::RouteDraft(std::shared_ptr<Configs::RouteProfile> route) : m_route(std::move(route)) {}

    std::optional<ServiceError> RouteDraft::apply(const QJsonObject &body) {
        FieldReader fields(body);
        const auto name = fields.text(u"name"_s);
        const auto defaultOutbound = fields.number(u"default_outbound"_s);
        const auto rawRoute = fields.text(u"raw_route"_s);
        const auto preventModifications = fields.flag(u"prevent_modifications"_s);
        const auto remoteUrl = fields.text(u"remote_url"_s);
        const auto autoUpdate = fields.flag(u"auto_update"_s);
        const auto customDns = fields.flag(u"custom_dns"_s);
        const auto endpoints = fields.profileIds(u"endpoints"_s);
        const auto withInnerHops = fields.profileIds(u"inner_hop_endpoints"_s);
        if (!fields.problem().isEmpty()) return BadRequest(fields.problem());

        auto &route = *m_route;
        // A profile that was read has these fields in any case, so it can be sent back as it is: empty ones are fine everywhere.
        const auto onlyFor = [](QLatin1StringView field, QLatin1StringView kind) {
            return BadRequest(u"\"%1\" applies only to %2 routing profiles"_s.arg(field, kind));
        };
        if (!route.isRaw && !rawRoute.value_or(QString()).isEmpty()) return onlyFor("raw_route"_L1, "raw"_L1);
        if (!route.isRaw && preventModifications.value_or(false)) return onlyFor("prevent_modifications"_L1, "raw"_L1);
        if (!route.isRemote && !remoteUrl.value_or(QString()).isEmpty()) return onlyFor("remote_url"_L1, "remote"_L1);
        if (!route.isRemote && autoUpdate.value_or(false)) return onlyFor("auto_update"_L1, "remote"_L1);

        const bool hasRules = fields.has(u"rules"_s);
        const bool hasSimpleLists = fields.has(u"simple"_s);
        const bool hasDns = fields.has(u"dns"_s);
        if (hasRules) {
            if (const auto why = takeRules(body.value("rules"_L1)); !why.isEmpty()) return BadRequest(why);
        }
        if (hasSimpleLists) {
            if (const auto why = takeSimpleLists(body.value("simple"_L1)); !why.isEmpty()) return BadRequest(why);
        }
        if (hasDns) {
            if (const auto why = takeDns(body.value("dns"_L1)); !why.isEmpty()) return BadRequest(why);
        }
        takeEndpoints(endpoints, withInnerHops);
        if (!route.isRaw && (hasRules || hasSimpleLists)) nameRules();

        if (name) route.name = name->trimmed();
        route.defaultOutboundID = defaultOutbound.value_or(route.defaultOutboundID);
        if (route.isRaw) {
            if (rawRoute) {
                // Laid out evenly. Text that is no object stays as it is, for finish() to complain about.
                const auto document = QJsonDocument::fromJson(rawRoute->toUtf8());
                route.rawRoute = document.isObject() ? QJsonObject2QString(document.object(), false) : *rawRoute;
            }
            route.preventModifications = preventModifications.value_or(route.preventModifications);
        }
        if (route.isRemote) {
            if (remoteUrl) {
                route.remoteURL = remoteUrl->trimmed();
                if (!isRemoteAddress(route.remoteURL)) m_problems << u"remote_url: The remote URL must be an http or https URL"_s;
            }
            route.autoUpdate = autoUpdate.value_or(route.autoUpdate);
        }

        route.customDns = customDns.value_or(route.customDns);
        if (route.customDns && !route.dns) route.dns = Configs::RouteDns::Global();
        if (route.dns && (hasDns || customDns.value_or(false))) {
            if (const auto why = route.dns->Problem(); !why.isEmpty()) m_problems << u"dns: %1"_s.arg(why);
        }
        return std::nullopt;
    }

    QString RouteDraft::takeRules(const QJsonValue &rules) {
        if (!rules.isArray()) return u"\"rules\" must be an array of rules"_s;
        const auto items = rules.toArray();
        if (m_route->isRaw) return items.isEmpty() ? QString() : u"\"rules\" applies only to structured routing profiles"_s;

        QList<std::shared_ptr<Configs::RouteRule>> taken;
        for (qsizetype i = 0; i < items.size(); ++i) {
            QString why;
            const auto rule = RuleJson::Read(items.at(i), &why);
            if (rule == nullptr) return u"Rule %1: %2"_s.arg(QString::number(i + 1), why);
            if (!rule->isEmpty()) {
                taken << rule;
            } else if (rule->type == Configs::custom) {
                m_warnings << u"rules: The rule \"%1\" was left out: it is empty"_s.arg(rule->name);
            }
        }
        m_route->Rules = taken;
        return {};
    }

    QString RouteDraft::takeSimpleLists(const QJsonValue &lists) {
        if (!lists.isObject()) return u"\"simple\" must be an object of rule texts"_s;
        const auto texts = lists.toObject();
        for (auto it = texts.begin(); it != texts.end(); ++it) {
            const bool isKnown = std::ranges::any_of(simpleLists, [&it](const SimpleList &list) { return it.key() == list.key; });
            if (!isKnown) return u"Unknown \"simple\" list \"%1\"; use proxy, direct, block or warp_bypass"_s.arg(it.key());
            if (!it.value().isNull() && !it.value().isString()) return u"\"simple.%1\" must be a string"_s.arg(it.key());
            if (m_route->isRaw && !it.value().toString().trimmed().isEmpty()) return u"\"simple\" applies only to structured routing profiles"_s;
        }
        if (m_route->isRaw) return {};

        for (const auto &[key, action] : simpleLists) {
            const auto text = texts.value(key);
            if (!text.isString()) continue;
            const auto complaints = m_route->UpdateSimpleRules(text.toString(), action, key);
            for (const auto &line : complaints.split(u'\n', Qt::SkipEmptyParts)) m_problems << u"simple: %1"_s.arg(line.trimmed());
        }
        return {};
    }

    // Only what is given changes. The rest stays as the profile has it or, if it has no DNS settings of its own yet, as it is for all.
    QString RouteDraft::takeDns(const QJsonValue &settings) {
        if (!settings.isObject()) return u"\"dns\" must be an object of DNS settings"_s;
        auto merged = m_route->dns.value_or(Configs::RouteDns::Global()).ToJson();
        const auto changes = settings.toObject();
        for (auto it = changes.begin(); it != changes.end(); ++it) {
            const auto now = merged.value(it.key());
            if (now.isUndefined()) return u"Unknown DNS setting \"%1\""_s.arg(it.key());
            if (it.value().isNull()) continue;
            if (now.isBool() && !it.value().isBool()) return u"\"dns.%1\" must be true or false"_s.arg(it.key());
            if (now.isString() && !it.value().isString()) return u"\"dns.%1\" must be a string"_s.arg(it.key());
            merged.insert(it.key(), it.value());
        }
        m_route->dns = Configs::RouteDns::FromJson(merged);
        return {};
    }

    // Only what the request names is a mistake of the request. What was in the profile before and does not fit any more goes away.
    void RouteDraft::takeEndpoints(const std::optional<QList<int>> &endpoints, const std::optional<QList<int>> &withInnerHops) {
        auto &route = *m_route;
        const auto wantedEndpoints = endpoints.value_or(route.endpointProfileIDs);
        const auto wantedInnerHops = withInnerHops.value_or(route.innerHopEndpointIDs);
        route.endpointProfileIDs.clear();
        route.innerHopEndpointIDs.clear();

        for (const int id : wantedEndpoints) {
            if (route.endpointProfileIDs.contains(id)) continue;
            const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
            if (profile == nullptr || profile->outbound == nullptr) {
                m_warnings << u"endpoints: Profile %1 no longer exists, so it was removed"_s.arg(id);
            } else if (endpoints && !Configs::CanBeAuxEndpoint(profile)) {
                m_problems << u"endpoints: Profile %1 cannot be an endpoint; only OpenVPN, OpenConnect and IKEv2 profiles, "
                              "and chains that exit through one, can"_s.arg(id);
            } else {
                route.endpointProfileIDs << id;
            }
        }
        for (const int id : wantedInnerHops) {
            if (route.innerHopEndpointIDs.contains(id)) continue;
            if (!route.endpointProfileIDs.contains(id)) {
                if (withInnerHops) m_problems << u"inner_hop_endpoints: Profile %1 is not one of the endpoints"_s.arg(id);
            } else if (!Configs::AuxEndpointInnerHops(id).isEmpty()) {
                route.innerHopEndpointIDs << id;
            }
        }
        route.SyncEndpointRules();
    }

    void RouteDraft::nameRules() {
        QSet<QString> taken;
        for (const auto &rule : std::as_const(m_route->Rules)) {
            if (rule->type == Configs::endpointPreferredBy) continue;
            const auto name = freeName(rule->name, taken);
            taken << name;
            if (name == rule->name) continue;
            m_warnings << u"rules: The rule \"%1\" was renamed to \"%2\": rule names must be unique and not empty"_s.arg(rule->name, name);
            rule->name = name;
        }
    }

    void RouteDraft::checkRules() {
        for (qsizetype i = 0; i < m_route->Rules.size(); ++i) {
            const auto &rule = *m_route->Rules.at(i);
            for (const auto &issue : rule.validate()) {
                (issue.severity == Validation::Severity::Error ? m_problems : m_warnings) << describe(i + 1, rule, issue);
            }
        }
    }

    std::optional<ServiceError> RouteDraft::finish() {
        const auto &route = *m_route;
        if (route.name.trimmed().isEmpty()) m_problems << u"name: The routing profile needs a name"_s;
        // The build cannot send the rest to a certain server.
        const auto fallbacks = {Configs::proxyID, Configs::directID, Configs::blockID, Configs::warpBypassID};
        if (std::ranges::find(fallbacks, route.defaultOutboundID) == fallbacks.end()) {
            m_problems << u"default_outbound: Use -1 (proxy), -2 (direct), -3 (block) or -5 (warp-bypass)"_s;
        }
        if (!route.isRaw) {
            checkRules();
        } else if (!QJsonDocument::fromJson(route.rawRoute.toUtf8()).isObject()) {
            m_problems << u"raw_route: The route must be a valid JSON object"_s;
        }
        if (m_problems.isEmpty()) return std::nullopt;
        return ServiceError{422, u"invalid_route"_s, u"The routing profile is not valid\n"_s + m_problems.join(u'\n')};
    }
}
