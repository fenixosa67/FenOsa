// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/RouteSharing.h"

#include "include/base/Compatibility.h"
#include "include/base/Json.h"
#include "include/base/Text.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/RawRoute.h"
#include "include/database/entities/RuleImport.h"
#include "include/validation/ValidationText.h"

#include <QJsonDocument>
#include <QObject>
#include <QSet>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace Configs {
    namespace {
        // Another computer has other numbers, so the servers go along by name.
        QJsonObject serverNames(const QJsonObject &route) {
            QJsonObject names;
            for (const int id : RawOutbounds(route)) {
                if (id < 0) continue;
                if (const auto server = dataManager->profilesRepo->GetProfile(id)) names[QString::number(id)] = server->name;
            }
            return names;
        }

        QJsonObject withLocalServers(const QJsonObject &route, const QJsonObject &names, QStringList &notes) {
            return ReplaceRawOutbounds(route, [&](int id) {
                if (id < 0) return QJsonValue(id);
                const auto number = QString::number(id);
                const auto name = names[number].toString();
                const auto server = name.isEmpty() ? nullptr : dataManager->profilesRepo->GetProfileByName(name);
                if (server) return QJsonValue(server->id);
                notes << u"outbound \"%1\" not found, using proxy"_s.arg(name.isEmpty() ? number : name);
                return QJsonValue(static_cast<int>(proxyID));
            });
        }

        QJsonArray sharedRules(const RouteProfile &profile, const QJsonArray &endpoints) {
            QSet<int> shared;
            for (const auto &endpoint : endpoints) {
                shared << endpoint["id"_L1].toInt();
                if (!endpoint["inner_hops"_L1].toBool()) continue;
                for (const auto &hop : endpoint["hops"_L1].toArray()) shared << hop["id"_L1].toInt();
            }
            QJsonArray rules;
            for (const auto &rule : profile.Rules) {
                const bool kept = rule->type == custom || (rule->type == endpointPreferredBy ? shared.contains(rule->outboundID) : !rule->isEmpty());
                if (!kept) continue;
                if (const auto json = rule->to_share_json(); !json.isEmpty()) rules << json;
            }
            return rules;
        }

        void readDns(RouteProfile &profile, const QJsonValue &json, QStringList &notes) {
            if (!json.isObject()) return;
            const auto dns = RouteDns::FromJson(json.toObject());
            if (const auto problem = dns.Problem(); !problem.isEmpty()) {
                notes << ValidationText::tr("The profile's own DNS settings were dropped, so it uses the global ones: %1").arg(problem);
                return;
            }
            profile.customDns = true;
            profile.dns = dns;
        }

        void readRules(RouteProfile &profile, const QJsonObject &json, const QHash<int, int> &endpoints, QStringList &notes) {
            const auto outbound = json["default_outbound"_L1].toString();
            profile.defaultOutboundID = stringToOutboundID(outbound);
            if (!outbound.isEmpty() && outboundIDToString(profile.defaultOutboundID) != outbound)
                notes << ValidationText::tr("The default outbound \"%1\" is unknown, so proxy is used.").arg(outbound);

            int position = 0, unnamed = 0;
            for (const auto &item : json["rules"_L1].toArray()) {
                ++position;
                if (!item.isObject()) {
                    notes << ValidationText::tr("Rule #%1 is not a JSON object and was skipped.").arg(position);
                    continue;
                }
                const auto rule = RuleFromJson(item.toObject(), position, notes);
                if (!rule) continue;
                if (rule->type == endpointPreferredBy) rule->outboundID = endpoints.value(rule->outboundID, INVALID_ID);
                if (rule->name.isEmpty()) rule->name = u"rule_%1"_s.arg(++unnamed);
                profile.Rules << rule;
            }
            profile.SyncEndpointRules();
        }

        std::shared_ptr<RouteProfile> profileFrom(const QJsonObject &json, SharedEndpoints mode, int &newEndpoints, QStringList &notes) {
            auto profile = std::make_shared<RouteProfile>();
            profile->name = json["name"_L1].toString();
            profile->isRaw = json["raw"_L1].toBool();

            EndpointAdoption endpoints(mode, notes);
            endpoints.run(json["endpoints"_L1].toArray());
            profile->endpointProfileIDs = endpoints.ids;
            profile->innerHopEndpointIDs = endpoints.withInnerHops;
            newEndpoints = endpoints.added;

            if (profile->isRaw) {
                profile->preventModifications = json["prevent_modifications"_L1].toBool();
                profile->rawRoute = QJsonObject2QString(withLocalServers(json["route"_L1].toObject(), json["outbound_names"_L1].toObject(), notes), false);
            } else {
                readRules(*profile, json, endpoints.localIds, notes);
            }
            readDns(*profile, json["dns"_L1], notes);
            return profile;
        }

        // The data of a link of the program; an error if there is none.
        std::optional<QString> payloadOf(const QString &link, QString &error) {
            const QUrl url(link);
            const auto data = url.path().mid(1);
            if (!url.isValid()) error = QObject::tr("Deep link is invalid");
            else if (data.isEmpty()) error = QObject::tr("Deep link has no data");
            return error.isEmpty() ? std::optional(data) : std::nullopt;
        }

        QJsonDocument documentFrom(const QByteArray &text) {
            for (const auto &json : {text, QByteArray::fromBase64(text, QByteArray::Base64UrlEncoding), QByteArray::fromBase64(text)})
                if (const auto document = QJsonDocument::fromJson(json); !document.isNull()) return document;
            return {};
        }
    }

    ImportedRoute ImportRoute(const QString &input, SharedEndpoints endpoints) {
        ImportedRoute result;
        auto text = input.trimmed();
        if (text.isEmpty()) {
            result.error = QObject::tr("Empty input");
            return result;
        }
        if (Fenosa::Compat::isLink(text, "route"_L1)) {
            const auto payload = payloadOf(text, result.error);
            if (!payload) return result;
            text = *payload;
        }

        QStringList notes;
        const auto document = documentFrom(text.toUtf8());
        if (document.isNull()) {
            result.error = QObject::tr("Input is not valid JSON, base64, or a FenOsa route link");
        } else if (document.isArray()) {
            if (const auto rules = RulesFromJson(document.array(), notes, result.error)) {
                result.profile = std::make_shared<RouteProfile>();
                result.profile->Rules = *rules;
                result.onlyRules = true;
            }
        } else {
            const auto json = document.object();
            const auto kind = json["kind"_L1].toString();
            if (kind == Fenosa::Compat::kRouteShareKind || kind == Fenosa::Compat::kOldRouteShareKind) result.profile = profileFrom(json, endpoints, result.newEndpoints, notes);
            else result.error = QObject::tr("Unrecognized route object");
        }
        result.notes = notes.join('\n');
        return result;
    }

    RemoteRoutes ImportRemoteRoutes(const QString &input) {
        RemoteRoutes result;
        const auto text = input.trimmed();
        result.isLink = Fenosa::Compat::isLink(text, "remoteroute"_L1);
        if (!result.isLink) return result;
        const auto payload = payloadOf(text, result.error);
        if (!payload) return result;
        const QString addresses = DecodeB64IfValid(*payload);
        if (addresses.isEmpty()) {
            result.error = QObject::tr("Base64 is invalid.");
            return result;
        }
        for (const auto &line : addresses.split('\n')) {
            const QUrl url(line.trimmed());
            if (!url.isValid() || (url.scheme() != "http"_L1 && url.scheme() != "https"_L1)) continue;
            auto profile = std::make_shared<RouteProfile>();
            profile->isRemote = true;
            profile->remoteURL = url.toString(QUrl::RemoveFragment);
            profile->name = url.fragment().isEmpty() ? url.host() : url.fragment();
            result.profiles << profile;
        }
        if (result.profiles.isEmpty()) result.error = QObject::tr("The link did not contain any valid http(s) routing profile URLs.");
        return result;
    }
}
