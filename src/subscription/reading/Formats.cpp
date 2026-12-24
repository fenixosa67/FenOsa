// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/reading/Formats.h"

#include "include/subscription/DocumentText.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>
#include <initializer_list>

namespace {
    using Subscription::Reading::JsonFormat;
    namespace Text = Subscription::Text;

    bool hasAll(const QJsonObject &object, std::initializer_list<const char *> keys) {
        return std::all_of(keys.begin(), keys.end(), [&](const char *key) { return object.contains(QLatin1String(key)); });
    }

    // Both cores call their list "outbounds". An entry of Xray names its protocol where one of sing-box names its type.
    bool hasXrayOutbounds(const QJsonObject &config) {
        const auto outbounds = config["outbounds"].toArray();
        return std::any_of(outbounds.begin(), outbounds.end(), [](const QJsonValue &item) { return item.toObject().contains("protocol"); });
    }

    JsonFormat formatOfList(const QJsonArray &list) {
        const auto first = list.first().toObject();
        if (first.contains("protocol")) return JsonFormat::XrayOutbounds;
        if (hasXrayOutbounds(first)) return JsonFormat::XrayConfigs;
        if (first.contains("type")) return JsonFormat::SingBoxOutbounds;
        if (hasAll(first, {"server", "server_port", "method"})) return JsonFormat::Sip008Servers;
        return JsonFormat::Unknown;
    }

    JsonFormat formatOfObject(const QJsonObject &object) {
        if (hasXrayOutbounds(object)) return JsonFormat::XrayConfig;
        if (object.contains("protocol")) return JsonFormat::XrayOutbound;
        if (object.contains("outbounds") || object.contains("endpoints")) return JsonFormat::SingBoxConfig;
        if (object.contains("type")) return JsonFormat::SingBoxOutbound;
        // What a TrustTunnel server answers at the address of its subscription.
        if (hasAll(object, {"upstream_protocol", "hostname", "address", "username"})) return JsonFormat::TrustTunnel;
        if (hasAll(object, {"version", "servers"})) return JsonFormat::Sip008;
        // YAML includes JSON, so such configs work in mihomo.
        if (object["proxies"].isArray()) return JsonFormat::Clash;
        return JsonFormat::Unknown;
    }

    bool isOneOf(std::string_view line, std::initializer_list<std::string_view> words) {
        return std::find(words.begin(), words.end(), line) != words.end();
    }

    bool beginsWithOneOf(std::string_view line, std::initializer_list<std::string_view> words) {
        return std::any_of(words.begin(), words.end(), [&](std::string_view word) { return line.starts_with(word); });
    }

    // It takes a sign of a server and a sign of a client: a server's own config has only the second.
    bool isOpenVpn(std::string_view text) {
        bool hasServer = false;
        bool isClient = false;
        Text::Lines lines(text);
        while (const auto raw = lines.next()) {
            const auto line = Text::trimmed(*raw);
            hasServer = hasServer || line.starts_with("remote ") || isOneOf(line, {"<ca>", "<secret>", "<tls-auth>", "<tls-crypt>", "<tls-crypt-v2>"});
            isClient = isClient || isOneOf(line, {"client", "tls-client"}) || beginsWithOneOf(line, {"dev ", "dev-type ", "proto "});
            if (hasServer && isClient) return true;
        }
        return false;
    }

    bool isAnyConnectXml(std::string_view text) {
        return text.find("<AnyConnectProfile") != std::string_view::npos || text.find("<ServerList") != std::string_view::npos;
    }

    // An option on the command line or a line of a config file. "array" cannot be used, but its refusal comes with a reason.
    bool namesOpenConnectProtocol(std::string_view line) {
        static const QRegularExpression option(QStringLiteral(
            R"((?:^|\s)--protocol[= ](?:anyconnect|array|f5|fortinet|gp|nc|pulse)\b|^protocol(?:[ \t]*=[ \t]*|[ \t]+)(?:anyconnect|array|f5|fortinet|gp|nc|pulse)$)"));
        return line.find("protocol") != std::string_view::npos
               && option.match(QString::fromUtf8(line.data(), static_cast<qsizetype>(line.size()))).hasMatch();
    }

    bool isOpenConnect(std::string_view text) {
        bool isFirst = true;
        Text::Lines lines(text);
        while (const auto raw = lines.next()) {
            const auto line = Text::trimmed(*raw);
            if (namesOpenConnectProtocol(line)) return true;
            if (!isFirst || line.empty() || line.front() == '#') continue;
            if (line.starts_with("openconnect ")) return true;
            isFirst = false;
        }
        return false;
    }
}

namespace Subscription::Reading {
    JsonFormat FormatOf(const QJsonDocument &json) {
        if (json.isObject()) return formatOfObject(json.object());
        return json.array().isEmpty() ? JsonFormat::Unknown : formatOfList(json.array());
    }

    TextFormat FormatOf(std::string_view text) {
        if (text.find("proxies:") != std::string_view::npos) return TextFormat::Clash;
        if (IsWireGuard(text)) return TextFormat::WireGuard;
        if (isOpenVpn(text)) return TextFormat::OpenVpn;
        if (isAnyConnectXml(text)) return TextFormat::AnyConnectXml;
        if (isOpenConnect(text)) return TextFormat::OpenConnect;
        return TextFormat::Links;
    }

    bool IsWireGuard(std::string_view text) {
        bool hasInterface = false;
        bool hasPeer = false;
        while (!hasInterface || !hasPeer) {
            const auto bracket = text.find('[');
            if (bracket == std::string_view::npos) return false;
            text.remove_prefix(bracket);
            hasInterface = hasInterface || Text::startsWith(text, "[interface]");
            hasPeer = hasPeer || Text::startsWith(text, "[peer]");
            text.remove_prefix(1);
        }
        return true;
    }

    bool IsMeantAsJson(std::string_view text) {
        if (text.starts_with('{')) return true;
        const auto inside = Text::trimmed(text.substr(1));
        return !inside.empty() && std::string_view("{[]\"-0123456789").find(inside.front()) != std::string_view::npos;
    }

    QByteArray WithoutBase64(QByteArray document) {
        const auto text = Text::bytes(document);
        QByteArray decoded;
        if (Text::isBase64(text)) decoded = Text::fromBase64(text);
        else if (Text::isWrappedBase64(text)) decoded = QByteArray::fromBase64(document);
        else if (Text::isUrlSafeBase64(text)) decoded = Text::fromBase64(text, QByteArray::Base64UrlEncoding);
        return decoded.isEmpty() ? document : decoded;
    }
}
