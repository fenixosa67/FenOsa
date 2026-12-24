// FenOsa · 2026-12-23 · GPL-3.0
#include "include/routing/ProvidedRoute.h"

#include "include/base/Compatibility.h"
#include "include/database/entities/RouteSharing.h"
#include "include/routing/HappRoute.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QUrl>

#include <algorithm>
#include <array>
#include <optional>

namespace Routing {
    namespace {
        RouteReading refusedRoute(const QString &why) {
            RouteReading reading;
            reading.error = why;
            return reading;
        }

        bool isNoRoute(const QString &text) { return text.isEmpty() || text.compare(QLatin1String("off"), Qt::CaseInsensitive) == 0; }

        // The outbounds that mean the same on every computer.
        bool isCommonOutbound(int id) { return id == Configs::proxyID || id == Configs::directID || id == Configs::blockID; }

        // Whether a provider may bring this rule: it names no server of ours, asks for no WARP, and leaves the destination alone.
        bool isRuleForAnybody(const Configs::RouteRule &rule) {
            if (rule.type == Configs::endpointPreferredBy || !rule.override_address.isEmpty() || !rule.override_port.isEmpty()) return false;
            if (rule.action == QLatin1String("route") || rule.action == QLatin1String("bypass"))
                return isCommonOutbound(rule.outboundID) || rule.outboundID == Configs::hijackDnsID;
            constexpr std::array harmless{QLatin1String("reject"), QLatin1String("hijack-dns"), QLatin1String("sniff"), QLatin1String("resolve"),
                                          QLatin1String("route-options")};
            return std::any_of(harmless.begin(), harmless.end(), [&rule](QLatin1String action) { return rule.action == action; });
        }

        RouteReading readOwnRouteLink(const QString &link) {
            const auto route = Configs::ImportRoute(link, Configs::SharedEndpoints::Skip);
            if (route.profile == nullptr) return refusedRoute(route.error);
            if (route.profile->isRaw) return refusedRoute(QObject::tr("a raw routing profile is not accepted from a subscription"));

            RouteReading reading;
            reading.profile = route.profile;
            auto &profile = *reading.profile;
            profile.customDns = false;
            profile.dns.reset();
            profile.endpointProfileIDs.clear();
            profile.innerHopEndpointIDs.clear();
            if (!isCommonOutbound(profile.defaultOutboundID)) profile.defaultOutboundID = Configs::proxyID;
            reading.skipped = static_cast<int>(profile.Rules.removeIf([](const auto &rule) { return !isRuleForAnybody(*rule); }));
            reading.taken = static_cast<int>(profile.Rules.size());
            return reading;
        }

        // "happ://routing/<action>/<data>". Other apps have the same link under their own scheme.
        struct RoutingLink {
            QString action;
            QString data;

            static std::optional<RoutingLink> in(const QString &text) {
                constexpr QLatin1String mark("://routing/");
                const auto at = text.indexOf(mark, 0, Qt::CaseInsensitive);
                if (at < 0) return std::nullopt;
                const auto rest = text.sliced(at + mark.size());
                const auto slash = rest.indexOf(u'/');
                if (slash < 0) return RoutingLink{rest.trimmed().toLower(), {}};
                return RoutingLink{rest.first(slash).trimmed().toLower(), QUrl::fromPercentEncoding(rest.sliced(slash + 1).toUtf8()).trimmed()};
            }
        };

        // In either alphabet, with or without the signs at the end, on one line or on several. Empty if it is something else.
        QByteArray fromAnyBase64(QString text) {
            text.removeIf([](QChar c) { return c.isSpace(); });
            auto data = text.replace(u'+', u'-').replace(u'/', u'_').toLatin1();
            while (data.endsWith('=')) data.chop(1);
            if (data.size() % 4 == 1) return {}; // cut off; Qt would not mind
            const auto decoded = QByteArray::fromBase64Encoding(data, QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
            return decoded ? *decoded : QByteArray();
        }

        RouteReading readHappText(const QString &text) {
            const auto json = text.startsWith(u'{') ? text.toUtf8() : fromAnyBase64(text);
            if (json.isEmpty()) return refusedRoute(QObject::tr("the routing profile is not valid base64"));
            const auto document = QJsonDocument::fromJson(json);
            if (!document.isObject()) return refusedRoute(QObject::tr("the routing profile is not a JSON object"));
            return ReadHappRoute(document.object());
        }

        RouteReading readProvidedText(const QString &text) {
            if (isNoRoute(text)) return {};
            if (Fenosa::Compat::isLink(text, QLatin1String("route"))) return readOwnRouteLink(text);
            const auto link = RoutingLink::in(text);
            if (!link) return readHappText(text);
            if (link->action == QLatin1String("off")) return {};
            if (link->action != QLatin1String("add") && link->action != QLatin1String("onadd"))
                return refusedRoute(QObject::tr("unknown routing link action \"%1\"").arg(link->action));
            return link->data.isEmpty() ? RouteReading() : readHappText(link->data);
        }
    }

    std::shared_ptr<Configs::RouteProfile> ReadProvidedRoute(const QString &value, int *imported, int *dropped, QString *error) {
        const auto reading = readProvidedText(value.trimmed());
        if (imported != nullptr) *imported = reading.taken;
        if (dropped != nullptr) *dropped = reading.skipped;
        if (error != nullptr) *error = reading.error;
        return reading.profile;
    }
}
