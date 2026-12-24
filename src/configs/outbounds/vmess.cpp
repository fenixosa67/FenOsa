// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/vmess.h"

#include <QJsonArray>
#include <QJsonDocument>

#include "include/base/Compatibility.h"
#include "include/base/Json.h"
#include "include/base/Text.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const QStringList vmessCiphers{u"auto"_s, u"none"_s, u"zero"_s, u"aes-128-gcm"_s, u"chacha20-poly1305"_s, u"aes-128-cfb"_s};

        // The core knows the ciphers in one spelling only.
        QString usualCipher(const QString &text) {
            const auto cipher = text.trimmed().toLower();
            return cipher.isEmpty() ? u"auto"_s : cipher;
        }

        // What v2rayN has a place for in its links.
        const Wire::Table<vmess> &vmessSettings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const Wire::Table<vmess> table{
                Setting("security", &vmess::cipher).inLinks("encryption").tidied(&usualCipher).must(Rules::OneOf(vmessCiphers))
                    .when([](const vmess &server) { return server.cipher != "auto"_L1; }),
                Setting("alter_id", &vmess::alter_id).inLinks("alterId"),
                Setting("alter-id", &vmess::alter_id).onlyInJson().when([](const vmess &) { return false; }),
            };
            return table;
        }

        const Wire::Table<vmess> &vmessOptions() {
            using Wire::Setting;
            static const Wire::Table<vmess> table{
                Setting("global_padding", &vmess::global_padding).inLinks("globalPadding"),
                Setting("global-padding", &vmess::global_padding).onlyInJson().when([](const vmess &) { return false; }),
                Setting("authenticated_length", &vmess::authenticated_length).inLinks("authenticatedLength"),
            };
            return table;
        }

        // Over TLS the core's own HTTP transport speaks HTTP/2, which a server that waits for the header does not answer.
        void reportVmessHttpOverTls() {
            ParseDiag::Error({}, ValidationText::tr("sing-box cannot send the raw TCP HTTP header over TLS, and FenOsa runs %1 only on sing-box.").arg("VMess"_L1));
        }

        // Without the second key of REALITY the check of the server would be weaker than its owner wants.
        bool needsSecondRealityKey(const QString &key, const QString &secondKey) {
            if (key.isEmpty() || secondKey.trimmed().isEmpty()) return false;
            ParseDiag::Error(u"pqv"_s, ValidationText::tr("sing-box cannot verify the REALITY ML-DSA-65 key, and ignoring it would weaken the server check. FenOsa runs %1 only on sing-box.").arg("VMess"_L1));
            return true;
        }

        // Programs write some values as numbers, lists or objects.
        QString v2rayNText(const QJsonValue &value) {
            if (value.isObject()) return QJsonObject2QString(value.toObject(), true);
            if (!value.isArray()) return value.toVariant().toString().trimmed();
            QStringList items;
            for (const auto &item : value.toArray()) items << item.toVariant().toString().trimmed();
            return items.join(u',');
        }

        // The ones of these keys that say something. They mean the same as in other links.
        QUrlQuery v2rayNQuery(const QJsonObject &object, const QStringList &keys) {
            QUrlQuery query;
            for (const auto &key : keys) {
                if (const auto text = v2rayNText(object.value(key)); !text.isEmpty()) query.addQueryItem(key, queryLiteral(text));
            }
            return query;
        }

        // The parts of a server read links. The address is there to make it one.
        Wire::LinkIn linkOfSettings(const QString &query) {
            return Wire::LinkIn(u"vmess://x@127.0.0.1:1?"_s + query);
        }

        QString v2rayNMode(const QJsonObject &object) {
            return object.value("tls"_L1).toString().trimmed().toLower();
        }

        // Some programs add "#name" to the packed JSON or pack it with the other alphabet.
        QJsonObject unpackedV2RayN(const QString &link) {
            const auto packed = SubStrBefore(SubStrAfter(link, u"vmess://"_s), u"#"_s);
            auto json = DecodeB64IfValid(packed);
            if (json.isEmpty()) json = DecodeB64IfValid(packed, QByteArray::Base64UrlEncoding);
            return QString2QJsonObject(QString::fromUtf8(json));
        }
    }

    // The core stops at an unknown one.
    void vmess::dropUnknownCipher() {
        if (vmessCiphers.contains(cipher)) return;
        ParseDiag::Warn(u"security"_s, ValidationText::tr("Unknown security, so auto was used. Use auto, none, zero, aes-128-gcm, chacha20-poly1305 or aes-128-cfb."), cipher);
        cipher = u"auto"_s;
    }

    bool vmess::readV2RayNTls(const QJsonObject &object) {
        const auto mode = v2rayNMode(object);
        const bool isReality = mode == "reality"_L1;
        if (!isReality && mode != "tls"_L1) {
            if (mode.isEmpty() || mode == "none"_L1) return true;
            ParseDiag::Error(u"tls"_s, ValidationText::tr("Unsupported TLS mode; a VMess link can use only tls, reality or none."), object.value("tls"_L1).toString().trimmed());
            return true;
        }
        if (isReality && needsSecondRealityKey(v2rayNText(object.value("pbk"_L1)), v2rayNText(object.value("pqv"_L1)))) return false;
        auto query = v2rayNQuery(object, {u"sni"_s, u"alpn"_s, u"fp"_s, u"cs"_s, u"pcs"_s, u"pinSHA256"_s, u"ech"_s, u"pbk"_s, u"sid"_s});
        query.addQueryItem(u"security"_s, mode);
        const auto insecure = v2rayNText(object.value(object.contains("insecure"_L1) ? "insecure"_L1 : "allowInsecure"_L1));
        if (insecure == "1"_L1 || insecure == "true"_L1) query.addQueryItem(u"allowInsecure"_s, u"1"_s);
        tls.readLink(linkOfSettings(query.toString(QUrl::FullyEncoded)));
        return true;
    }

    void vmess::readV2RayNTransport(const QJsonObject &object, bool isRawHttp) {
        const auto network = SingBoxTransportType(object.value("net"_L1).toString());
        transport.type = isRawHttp || network == "h2"_L1 ? u"http"_s : network == "raw"_L1 ? u"tcp"_s : network;
        transport.host = object.value("host"_L1).toString();
        const auto path = object.value("path"_L1).toString();
        if (transport.type == "grpc"_L1) transport.service_name = path;
        else transport.path = path;
        if (isRawHttp) {
            transport.method = u"GET"_s;
            // The core sends one path, others choose from a list.
            transport.path = path.section(u',', 0, 0, QString::SectionSkipEmpty).trimmed();
        }
        transport.takeEarlyData();
    }

    void vmess::readV2RayNExtra(const QString &query) {
        const auto from = linkOfSettings(query);
        transport.readLink(from);
        multiplex.readLink(from);
        // It does not turn TLS on: the JSON says that.
        if (tls.enabled) tls.readLink(from);
        dial.readLink(from);
        vmessOptions().read(*this, from);
        if (from.has(u"packetEncoding"_s)) takePacketEncoding(from.text(u"packetEncoding"_s));
    }

    bool vmess::readV2RayN(const QJsonObject &object) {
        const auto numberOf = [&object](QLatin1StringView key) { return object.value(key).toVariant().toInt(); };
        name = object.value("ps"_L1).toString();
        server = toAceHost(object.value("add"_L1).toString());
        server_port = numberOf("port"_L1);
        uuid = object.value("id"_L1).toString();
        alter_id = numberOf("aid"_L1);
        cipher = usualCipher(object.value("scy"_L1).toString());
        dropUnknownCipher();

        const auto network = SingBoxTransportType(object.value("net"_L1).toString());
        const bool isRaw = network.isEmpty() || network == "tcp"_L1 || network == "raw"_L1;
        const bool isRawHttp = isRaw && object.value("type"_L1).toString() == "http"_L1;
        readV2RayNTransport(object, isRawHttp);
        if (!readV2RayNTls(object)) return false;

        QStringList onlyForXray{u"fm"_s, u"finalmask"_s};
        // Xray checks the names in a certificate only for plain TLS.
        if (v2rayNMode(object) == "tls"_L1) onlyForXray << u"vcn"_s;
        ReportXrayOnlyLinkKeys(v2rayNQuery(object, onlyForXray), XrayOnlyLinkLayer::Tcp);

        const auto extra = Fenosa::Compat::vmessExtra(object);
        if (!extra.isEmpty()) readV2RayNExtra(extra);
        // Otherwise it was said while that was read.
        const bool isNamedInExtra = QUrlQuery(extra).hasQueryItem(u"serviceName"_s);
        if (transport.type == "grpc"_L1 && !isNamedInExtra) ReportGrpcCustomPath(transport.service_name, u"path"_s);
        if (isRawHttp && transport.type == "http"_L1 && tls.enabled) reportVmessHttpOverTls();
        return !uuid.isEmpty() && !server.isEmpty();
    }

    bool vmess::readLink(const Wire::LinkIn &from) {
        if (const auto object = unpackedV2RayN(from.raw()); !object.isEmpty()) return readV2RayN(object);

        // The other form is like that of VLESS.
        if (!from.isValid()) return false;
        if (from.has(u"pbk"_s) && needsSecondRealityKey(u"pbk"_s, from.text(u"pqv"_s))) return false;
        const bool isWhole = V2RayServer::readLink(from);
        vmessSettings().read(*this, from);
        vmessOptions().read(*this, from);
        dropUnknownCipher();
        if (from.has(u"packetEncoding"_s)) takePacketEncoding(from.text(u"packetEncoding"_s));

        const bool isPlainTls = tls.enabled && !tls.reality.enabled;
        ReportXrayOnlyLinkKeys(from.query(), XrayOnlyLinkLayer::Tcp, isPlainTls ? QStringList() : QStringList{u"vcn"_s});
        if (tls.enabled && transport.type == "http"_L1 && AsksForRawHttp(from)) reportVmessHttpOverTls();
        return isWhole;
    }

    bool vmess::readSaved(const QJsonObject &object) {
        if (!V2RayServer::readSaved(object)) return false;
        vmessSettings().read(*this, object);
        vmessOptions().read(*this, object);
        if (ParseDiag::Active()) dropUnknownCipher();
        return true;
    }

    bool vmess::readClash(const clash::Entry &entry) {
        if (!V2RayServer::readClash(entry)) return false;
        cipher = usualCipher(QString::fromStdString(entry.cipher));
        dropUnknownCipher();
        alter_id = entry.alterId;
        global_padding = entry.global_padding;
        authenticated_length = entry.authenticated_length;
        // Clash prefers XUDP when both are asked for.
        const auto encoding = QString::fromStdString(entry.packet_encoding).trimmed();
        const bool isPacketAddr = entry.packet_addr || encoding == "packet"_L1;
        takePacketEncoding(entry.xudp ? u"xudp"_s : isPacketAddr && encoding != "xudp"_L1 ? u"packetaddr"_s : encoding);
        // Only "network: http" has a method, and it means the header. HTTP/2 is "h2".
        if (tls.enabled && transport.type == "http"_L1 && !transport.method.isEmpty()) reportVmessHttpOverTls();
        return true;
    }

    // Other programs pass over the field that this goes into.
    QUrlQuery vmess::v2rayNExtra() const {
        QUrlQuery extra;
        transport.writeLink(extra, tls.enabled);
        multiplex.writeLink(extra);
        vmessOptions().write(*this, extra);
        if (packet_encoding != "xudp"_L1) extra.addQueryItem(u"packetEncoding"_s, packetEncodingInLinks());

        static const QStringList inPlace{u"security"_s, u"sni"_s, u"allowInsecure"_s, u"alpn"_s, u"cs"_s, u"fp"_s};
        QUrlQuery protection;
        tls.writeLink(protection);
        for (const auto &[key, value] : protection.queryItems()) {
            if (!inPlace.contains(key)) extra.addQueryItem(key, value);
        }
        dial.writeLink(extra);
        return extra;
    }

    QString vmess::link() const {
        const bool isHttp = transport.type == "http"_L1;
        const bool isRawHttp = isHttp && !tls.enabled;
        const bool isRaw = isRawHttp || transport.type.isEmpty() || transport.type == "tcp"_L1;
        QJsonObject object{
            {u"v"_s, u"2"_s},
            {u"ps"_s, name},
            {u"add"_s, server},
            {u"port"_s, QString::number(server_port)},
            {u"id"_s, uuid},
            {u"aid"_s, QString::number(alter_id)},
            {u"scy"_s, cipher.isEmpty() ? u"auto"_s : cipher},
            {u"net"_s, isRaw ? u"tcp"_s : isHttp ? u"h2"_s : transport.type},
            {u"type"_s, isRawHttp ? u"http"_s : u"none"_s},
            {u"host"_s, transport.host},
            {u"path"_s, transport.type == "grpc"_L1 ? transport.service_name : transport.path},
            {u"tls"_s, tls.enabled ? u"tls"_s : QString()},
            {u"sni"_s, tls.server_name},
            {u"alpn"_s, tls.alpn.join(u',')},
            {u"fp"_s, tls.utls.fingerprint},
        };
        if (!tls.cipher_suites.isEmpty()) object.insert("cs"_L1, tls.cipher_suites.join(u':'));
        if (tls.insecure) object.insert("allowInsecure"_L1, u"1"_s);
        if (const auto extra = v2rayNExtra(); !extra.isEmpty()) object.insert(Fenosa::Compat::kVmessExtra, extra.toString(QUrl::FullyEncoded));
        return "vmess://"_L1 + QString::fromLatin1(QJsonDocument(object).toJson(QJsonDocument::Compact).toBase64());
    }

    QJsonObject vmess::saved() const {
        auto object = V2RayServer::saved();
        vmessSettings().write(*this, object);
        vmessOptions().write(*this, object);
        return object;
    }

    BuildResult vmess::build() const {
        auto result = V2RayServer::build();
        if (!result.error.isEmpty()) return result;
        vmessSettings().build(*this, result.object);
        vmessOptions().build(*this, result.object);
        return result;
    }

    QString vmess::typeName() const {
        return u"VMess"_s;
    }

    SecurityInfo vmess::security() const {
        auto info = V2RayServer::security();
        const bool isPlain = cipher == "none"_L1 || cipher == "zero"_L1;
        if (info.level != SecurityLevel::None || isPlain) return info;
        // Its own encryption is not enough to count as safe.
        info.label = QObject::tr("Insecure");
        info.level = SecurityLevel::Weak;
        return info;
    }

    void vmess::check(Validation::Issues &into) const {
        V2RayServer::check(into);
        vmessSettings().check(*this, into);
    }
} // namespace Configs
