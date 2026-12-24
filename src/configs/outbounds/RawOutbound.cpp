// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/RawOutbound.h"

#include <QJsonArray>
#include <QObject>

#include <algorithm>
#include <memory>
#include <optional>

#include "include/configs/common/OutboundFactory.h"
#include "include/configs/common/xrayStreamSetting.h"
#include "include/configs/outbounds/VlessEncryption.h"
#include "include/configs/parts/Server.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        bool isGroup(const QString &type) {
            return type == "selector"_L1 || type == "urltest"_L1;
        }

        // The parts of the cores that need no server.
        bool isSingBoxOwn(const QString &type) {
            return type == "direct"_L1 || type == "block"_L1 || type == "dns"_L1;
        }

        bool isXrayOwn(const QString &protocol) {
            static const QStringList own{u"freedom"_s, u"direct"_s, u"blackhole"_s, u"block"_s, u"dns"_s, u"loopback"_s};
            return own.contains(protocol);
        }

        // The program's own type for it. Null when there is none.
        std::unique_ptr<Server> knownServer(const QJsonObject &written) {
            const auto type = written.value("type"_L1).toString();
            if (type.isEmpty() || type == "custom"_L1 || isGroup(type) || isSingBoxOwn(type)) return {};
            std::unique_ptr<Server> server(NewOutboundByType(type));
            if (server->invalid) return {};
            server->readSaved(written);
            return server;
        }

        // Keys count in any case. Which of several spellings Xray ends up with is hard to foresee, so what is shown to the user
        // relies only on what all of them say.
        QJsonValue agreedValue(const QJsonObject &object, const QString &name) {
            const auto keys = XrayKeys(object, name);
            const auto first = object.value(keys.value(0));
            const bool isAgreed = !keys.isEmpty() && std::ranges::all_of(keys, [&](const QString &key) { return object.value(key) == first; });
            return isAgreed ? first : QJsonValue(QJsonValue::Undefined);
        }

        // For names that Xray reads in any case: empty when there is none, nothing when they differ.
        std::optional<QString> agreedName(const QList<QJsonObject> &objects, const QString &key) {
            QStringList names;
            for (const auto &object : objects) {
                for (const auto &spelling : XrayKeys(object, key)) names << object.value(spelling).toString().toLower();
            }
            names.removeDuplicates();
            if (names.size() > 1) return std::nullopt;
            return names.value(0);
        }

        struct XrayPeer {
            QJsonObject server, user;
        };

        // An address right in the settings replaces the lists that Xray had for servers and users before, and the user with them.
        XrayPeer xrayPeer(const QJsonObject &outbound) {
            const auto protocol = agreedName({outbound}, u"protocol"_s).value_or(QString());
            if (protocol.isEmpty()) return {};
            const auto settings = agreedValue(outbound, u"settings"_s).toObject();
            const auto addresses = XrayKeys(settings, u"address"_s);
            const auto missing = std::ranges::count_if(addresses, [&](const QString &key) { return settings.value(key).isNull(); });
            if (missing > 0 && missing < addresses.size()) return {};
            if (missing < addresses.size()) return {settings, settings};
            const bool isVnext = protocol == "vmess"_L1 || protocol == "vless"_L1;
            const auto server = agreedValue(settings, isVnext ? u"vnext"_s : u"servers"_s).toArray().at(0).toObject();
            return {server, agreedValue(server, u"users"_s).toArray().at(0).toObject()};
        }

        // By itself, whatever is around it: both legs of XHTTP too.
        bool isXrayEncrypted(const QString &protocol, const XrayPeer &peer) {
            if (protocol == "wireguard"_L1) return true;
            if (protocol == "vless"_L1) return IsVlessEncrypted(agreedValue(peer.user, u"encryption"_s).toString());
            const auto method = XrayLower(agreedValue(peer.server, u"method"_s).toString());
            return protocol == "shadowsocks"_L1 && !method.isEmpty() && method != "none"_L1 && method != "plain"_L1;
        }

        QString xrayCarrier(const QJsonObject &stream) {
            const auto first = [&stream](const QString &name) { return stream.value(XrayKeys(stream, name).value(0)); };
            const auto method = first(u"method"_s).toString();
            const auto network = NormalizeXrayNetwork(method.isEmpty() ? first(u"network"_s).toString() : method);
            const bool isXdns = network == "kcp"_L1 && XrayFinalmaskHasXdns(first(u"finalmask"_s).toObject());
            return isXdns ? u"XDNS"_s : DisplayTransportName(network);
        }

        bool allowsAnyCertificate(const QList<QJsonObject> &streams) {
            bool isAllowed = false;
            for (auto stream : streams) {
                EditXrayObjects(stream, u"tlsSettings"_s, [&isAllowed](const QJsonObject &tls, const QString &) {
                    for (const auto &key : XrayKeys(tls, u"allowInsecure"_s)) isAllowed |= tls.value(key).toBool();
                    return false;
                });
            }
            return isAllowed;
        }

        // How the stream itself is protected.
        SecurityInfo xrayStreamSecurity(const QJsonObject &outbound) {
            // All spellings fill the same stream.
            QList<QJsonObject> streams;
            bool isReadable = true;
            for (const auto &key : XrayKeys(outbound, u"streamSettings"_s)) {
                isReadable &= outbound.value(key).isObject();
                streams << outbound.value(key).toObject();
            }
            const auto security = isReadable ? agreedName(streams, u"security"_s).value_or(QString()) : QString();
            const auto info = [&](const QString &label, SecurityLevel level) { return SecurityInfo{label, xrayCarrier(streams.value(0)), level}; };
            if (security == "reality"_L1) return info(QObject::tr("Reality"), SecurityLevel::Secure);
            if (security != "tls"_L1) return info(QObject::tr("Raw"), SecurityLevel::None);
            if (allowsAnyCertificate(streams)) return info(QObject::tr("Insecure TLS"), SecurityLevel::Weak);
            return info(QObject::tr("TLS"), SecurityLevel::Secure);
        }
    }

    QJsonObject SingBoxEgress(const QJsonObject &config) {
        const auto outbounds = config.value("outbounds"_L1).toArray();
        auto tag = config.value("route"_L1).toObject().value("final"_L1).toString();
        // A group leads on to another outbound. Groups in a circle lead nowhere.
        for (int steps = 0; steps < 5; ++steps) {
            const auto found = std::find_if(outbounds.begin(), outbounds.end(), [&tag](const QJsonValue &item) {
                // Without a name it is the first one.
                return tag.isEmpty() || item.toObject().value("tag"_L1).toString() == tag;
            });
            if (found == outbounds.end()) return {};
            const auto outbound = found->toObject();
            const auto type = outbound.value("type"_L1).toString();
            if (!isGroup(type)) return outbound;
            tag = outbound.value("default"_L1).toString();
            if (tag.isEmpty()) tag = outbound.value("outbounds"_L1).toArray().at(0).toString();
        }
        return {};
    }

    QJsonObject XrayEgress(const QJsonObject &config) {
        for (const auto &item : config.value("outbounds"_L1).toArray()) {
            const auto outbound = item.toObject();
            if (!isXrayOwn(outbound.value("protocol"_L1).toString())) return outbound;
        }
        return {};
    }

    SecurityInfo SingBoxSecurity(const QJsonObject &outbound) {
        const auto server = knownServer(outbound);
        if (!server) return {};
        return WithPrivateServer(server->security(), server->address());
    }

    QJsonObject SingBoxIdentity(const QJsonObject &outbound) {
        const auto server = knownServer(outbound);
        return server ? server->identity() : QJsonObject();
    }

    XrayAddress XrayServerAddress(const QJsonObject &outbound) {
        const auto server = xrayPeer(outbound).server;
        return {agreedValue(server, u"address"_s), agreedValue(server, u"port"_s)};
    }

    SecurityInfo XraySecurity(const QJsonObject &outbound) {
        const auto named = agreedName({outbound}, u"protocol"_s);
        if (named && (named->isEmpty() || isXrayOwn(*named))) return {};
        // Not known when the spellings differ, but TLS still counts then.
        const auto protocol = named.value_or(QString());
        const auto host = XrayServerAddress(outbound).host.toString();
        const bool isEncrypted = isXrayEncrypted(protocol, xrayPeer(outbound));

        auto info = xrayStreamSecurity(outbound);
        if (!isEncrypted) info = WithXrayDownloadLeg(info, host, XrayDownloadLeg(outbound));
        if (info.level == SecurityLevel::None && (isEncrypted || protocol == "vmess"_L1)) {
            info.label = isEncrypted ? QObject::tr("Encrypted") : QObject::tr("Insecure");
            info.level = isEncrypted ? SecurityLevel::Secure : SecurityLevel::Weak;
        }
        return WithPrivateServer(info, host);
    }

    QJsonObject XrayIdentity(const QJsonObject &outbound) {
        const auto protocol = outbound.value("protocol"_L1).toString();
        if (protocol.isEmpty() || isXrayOwn(protocol)) return {};
        const auto address = XrayServerAddress(outbound);
        QJsonObject identity{{u"protocol"_s, protocol}};
        // Undefined values are left out.
        identity.insert("server"_L1, address.host);
        identity.insert("server_port"_L1, address.port);

        const auto stream = outbound.value("streamSettings"_L1).toObject();
        QJsonObject shown;
        for (const auto &key : {u"network"_s, u"security"_s}) {
            if (const auto text = stream.value(key).toString(); !text.isEmpty()) shown.insert(key, text);
        }
        const auto security = shown.value("security"_L1).toString();
        if (security == "tls"_L1 || security == "reality"_L1) {
            const auto settings = stream.value(security + "Settings"_L1).toObject();
            shown.insert("sni"_L1, settings.value("serverName"_L1));
            shown.insert("fingerprint"_L1, settings.value("fingerprint"_L1));
        }
        if (!shown.isEmpty()) identity.insert("stream"_L1, shown);
        return identity;
    }
} // namespace Configs
