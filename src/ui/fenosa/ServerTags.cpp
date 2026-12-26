// FenOsa · 2026-12-26 · GPL-3.0
#include "include/ui/fenosa/ServerTags.h"

#include "include/configs/outbounds/custom.h"
#include "include/configs/outbounds/hysteria.h"
#include "include/configs/outbounds/xrayVless.h"
#include "include/database/entities/Profile.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace Fenosa {
    using namespace Qt::StringLiterals;

    namespace {
        using Kind = ServerTag::Kind;

        // The names that both cores and the links use, as people know them.
        const QHash<QString, QString> &protocolNames() {
            static const QHash<QString, QString> known{
                {u"vless"_s, u"VLESS"_s}, {u"vmess"_s, u"VMess"_s}, {u"trojan"_s, u"Trojan"_s}, {u"shadowsocks"_s, u"Shadowsocks"_s},
                {u"hysteria"_s, u"Hysteria"_s}, {u"hysteria2"_s, u"Hysteria2"_s}, {u"tuic"_s, u"TUIC"_s}, {u"anytls"_s, u"AnyTLS"_s},
                {u"wireguard"_s, u"WireGuard"_s}, {u"socks"_s, u"SOCKS"_s}, {u"http"_s, u"HTTP"_s}, {u"shadowtls"_s, u"ShadowTLS"_s},
                {u"ssh"_s, u"SSH"_s}, {u"naive"_s, u"NaiveProxy"_s},
            };
            return known;
        }

        QString protocolName(const QString &name) { return protocolNames().value(name.toLower(), name); }

        QString transportName(const QString &name) {
            static const QHash<QString, QString> known{
                {QString(), u"TCP"_s}, {u"raw"_s, u"TCP"_s}, {u"tcp"_s, u"TCP"_s}, {u"ws"_s, u"WS"_s}, {u"websocket"_s, u"WS"_s},
                {u"grpc"_s, u"gRPC"_s}, {u"xhttp"_s, u"XHTTP"_s}, {u"splithttp"_s, u"XHTTP"_s}, {u"httpupgrade"_s, u"HTTPUpgrade"_s},
                {u"kcp"_s, u"mKCP"_s}, {u"mkcp"_s, u"mKCP"_s}, {u"http"_s, u"HTTP/2"_s}, {u"h2"_s, u"HTTP/2"_s}, {u"quic"_s, u"QUIC"_s},
            };
            return known.value(name.toLower(), name.toUpper());
        }

        // Only these three are carried in different ways; with the others the protocol says it all.
        bool hasTransport(const QString &protocol) {
            return protocol == "vless"_L1 || protocol == "vmess"_L1 || protocol == "trojan"_L1;
        }

        QList<ServerTag> tags(const QString &protocol, const QString &transport, const QString &security) {
            QList<ServerTag> result{{Kind::Protocol, protocolName(protocol)}};
            if (hasTransport(protocol)) result << ServerTag{Kind::Transport, transportName(transport)};
            if (security == "tls"_L1 || security == "reality"_L1) result << ServerTag{Kind::Security, security.toUpper()};
            return result;
        }

        QList<ServerTag> tagsOfXray(const QJsonObject &outbound) {
            const auto stream = outbound["streamSettings"_L1].toObject();
            const auto network = stream[stream.contains("network"_L1) ? "network"_L1 : "method"_L1].toString();
            return tags(outbound["protocol"_L1].toString().toLower(), network, stream["security"_L1].toString().toLower());
        }

        QList<ServerTag> tagsOfSing(const QJsonObject &outbound) {
            const auto tls = outbound["tls"_L1].toObject();
            const bool isReality = tls["reality"_L1].toObject()["enabled"_L1].toBool();
            return tags(outbound["type"_L1].toString().toLower(), outbound["transport"_L1].toObject()["type"_L1].toString(),
                        isReality ? u"reality"_s : tls["enabled"_L1].toBool() ? u"tls"_s : QString());
        }

        // The way out of a whole configuration: what is called "proxy", else the first that is a server at all.
        QJsonObject serverIn(const QJsonObject &config, QLatin1String typeKey) {
            static const QStringList builtIn{u"freedom"_s, u"blackhole"_s, u"dns"_s, u"loopback"_s, u"block"_s, u"direct"_s, u"selector"_s, u"urltest"_s};
            QJsonObject first;
            for (const auto &item : config["outbounds"_L1].toArray()) {
                const auto outbound = item.toObject();
                if (builtIn.contains(outbound[typeKey].toString())) continue;
                if (outbound["tag"_L1].toString() == "proxy"_L1) return outbound;
                if (first.isEmpty()) first = outbound;
            }
            return first;
        }

        QList<ServerTag> tagsOfCustom(const Configs::Custom &custom) {
            const bool isXray = custom.type.startsWith("xray"_L1);
            const auto key = isXray ? "protocol"_L1 : "type"_L1;
            const auto json = QJsonDocument::fromJson(custom.config.toUtf8()).object();
            const bool isWhole = custom.type == QLatin1String(Configs::Custom::CustomFullConfig) || custom.type == QLatin1String(Configs::Custom::CustomXrayFullConfig);
            const auto outbound = isWhole ? serverIn(json, key) : json;
            QList<ServerTag> result;
            if (!outbound[key].toString().isEmpty()) result = isXray ? tagsOfXray(outbound) : tagsOfSing(outbound);
            result << ServerTag{Kind::Format, u"JSON"_s};
            return result;
        }
    }

    QList<ServerTag> serverTags(const Configs::Profile &profile) {
        if (const auto *custom = profile.Custom()) return tagsOfCustom(*custom);
        if (const auto *vless = profile.XrayVLESS()) return tags(u"vless"_s, vless->streamSetting.network, vless->streamSetting.security.toLower());
        if (const auto *hysteria = profile.Hysteria()) return tags(hysteria->protocol_version == "1"_L1 ? u"hysteria"_s : u"hysteria2"_s, {}, u"tls"_s);
        const auto parts = profile.outbound->parts();
        const bool isReality = parts.tls != nullptr && parts.tls->isReality();
        const bool isTls = parts.tls != nullptr && (parts.tls->enabled || profile.outbound->traits().isAlwaysTls);
        const auto security = isReality ? u"reality"_s : isTls ? u"tls"_s : QString();
        if (!hasTransport(profile.type)) {
            QList<ServerTag> result{{Kind::Protocol, protocolNames().value(profile.type, profile.outbound->typeName())}};
            if (!security.isEmpty()) result << ServerTag{Kind::Security, security.toUpper()};
            return result;
        }
        return tags(profile.type, parts.transport != nullptr ? parts.transport->type : QString(), security);
    }
}
