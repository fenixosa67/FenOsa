// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/shadowsocks.h"

#include <QRegularExpression>

#include <algorithm>

#include "include/base/Text.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/ShadowsocksPlugin.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        struct Cipher {
            QLatin1StringView name;
            SecurityLevel level = SecurityLevel::Secure;
            // Of a method that takes keys instead of a password.
            int keyBytes = 0;
        };

        // The weak ones do not notice when the traffic is changed on its way, and are easy to recognize.
        constexpr Cipher shadowsocksCiphers[] = {
            {"2022-blake3-aes-128-gcm"_L1, SecurityLevel::Secure, 16},
            {"2022-blake3-aes-256-gcm"_L1, SecurityLevel::Secure, 32},
            {"2022-blake3-chacha20-poly1305"_L1, SecurityLevel::Secure, 32},
            {"none"_L1, SecurityLevel::None},
            {"aes-128-gcm"_L1},
            {"aes-192-gcm"_L1},
            {"aes-256-gcm"_L1},
            {"chacha20-ietf-poly1305"_L1},
            {"xchacha20-ietf-poly1305"_L1},
            {"aes-128-ctr"_L1, SecurityLevel::Weak},
            {"aes-192-ctr"_L1, SecurityLevel::Weak},
            {"aes-256-ctr"_L1, SecurityLevel::Weak},
            {"aes-128-cfb"_L1, SecurityLevel::Weak},
            {"aes-192-cfb"_L1, SecurityLevel::Weak},
            {"aes-256-cfb"_L1, SecurityLevel::Weak},
            {"rc4-md5"_L1, SecurityLevel::Weak},
            {"chacha20-ietf"_L1, SecurityLevel::Weak},
            {"xchacha20"_L1, SecurityLevel::Weak},
        };

        Cipher cipherNamed(const QString &name) {
            const auto end = std::end(shadowsocksCiphers);
            const auto found = std::find_if(std::begin(shadowsocksCiphers), end, [&name](const Cipher &cipher) { return cipher.name == name; });
            return found == end ? Cipher{} : *found;
        }

        // The core wants the exact name.
        QString cipherName(const QString &text) {
            const auto name = text.trimmed().toLower();
            if (name == "chacha20-poly1305"_L1) return u"chacha20-ietf-poly1305"_s;
            return name == "xchacha20-poly1305"_L1 ? u"xchacha20-ietf-poly1305"_s : name;
        }

        QString cipherKeyProblem(const QString &key, int bytes) {
            const bool hasSpace = std::any_of(key.begin(), key.end(), [](QChar c) { return c.isSpace(); });
            return hasSpace ? ValidationText::tr("Must not contain spaces.") : Validation::Base64Key(key, bytes);
        }

        const Wire::Table<shadowsocks> &shadowsocksSettings() {
            using Wire::Setting;
            static const Wire::Table<shadowsocks> table{
                Setting("method", &shadowsocks::method).onlyInJson().tidied(&cipherName),
                Setting("password", &shadowsocks::password).onlyInJson(),
                Setting("plugin", &shadowsocks::plugin).onlyInJson(),
                Setting("plugin_opts", &shadowsocks::plugin_opts).onlyInJson().trimmed(),
                Setting("uot", &shadowsocks::uot).onlyInLinks().asDigit(),
                Setting("network", &shadowsocks::network).onlyInJson().taken(&ImportOutboundNetwork).must(Validation::Rules::OneOf(outboundNetworks)),
            };
            return table;
        }

        QString fromAnyBase64(const QString &text) {
            const auto bytes = DecodeB64IfValid(text, QByteArray::Base64UrlEncoding);
            return QString::fromUtf8(bytes.isEmpty() ? DecodeB64IfValid(text) : bytes);
        }

        // The oldest links are base64 as a whole, up to the name or to parameters that were added behind it. Within, nothing is
        // escaped: the method ends at the first colon, the password at the last "@". Gives the link the form of today.
        QString withPlainAddress(const QString &link) {
            const auto name = link.indexOf(u'#');
            const auto text = name < 0 ? link : link.first(name);
            const auto parameters = text.indexOf(u'?');
            auto address = SubStrAfter(parameters < 0 ? text : text.first(parameters), u"://"_s);
            if (address.contains(u'@')) return link;
            if (parameters >= 0 && address.endsWith(u'/')) address.chop(1);

            address = fromAnyBase64(address);
            if (address.isEmpty()) return {};
            static const QRegularExpression whole(QRegularExpression::anchoredPattern(u"(.+?:.*)@(.+?):(\\d+)"_s), QRegularExpression::DotMatchesEverythingOption);
            if (const auto parts = whole.match(address); parts.hasMatch()) {
                const auto login = parts.captured(1).toUtf8().toBase64(QByteArray::Base64UrlEncoding);
                auto host = parts.captured(2);
                if (host.contains(u':') && !host.startsWith(u'[')) host = u'[' + host + u']';
                address = QString::fromLatin1(login) + u'@' + host + u':' + parts.captured(3);
            }
            if (parameters >= 0) address += (address.contains(u'?') ? u'&' : u'?') + text.sliced(parameters + 1);
            return "ss://"_L1 + address + (name < 0 ? QString() : link.sliced(name));
        }

        // Panels made for Xray put its transports and TLS into these links. The core has only plugins.
        bool hasNoStream(const Wire::LinkIn &link) {
            const auto refuse = [](const QString &key, const QString &value) {
                ParseDiag::Error(key, ValidationText::tr("sing-box's Shadowsocks has no Xray transports or TLS. Import the server's Xray configuration instead."), value);
                return false;
            };
            const auto valueOf = [&link](const QString &key) { return link.text(key).trimmed().toLower(); };
            const auto type = valueOf(u"type"_s), header = valueOf(u"headerType"_s), security = valueOf(u"security"_s);
            if (!type.isEmpty() && type != "tcp"_L1 && type != "raw"_L1) return refuse(u"type"_s, type);
            if (header == "http"_L1) return refuse(u"headerType"_s, header);
            return security.isEmpty() || security == "none"_L1 || refuse(u"security"_s, security);
        }

        // Xray hides the traffic of servers in ways that the core lacks, UDP separately from the rest.
        bool isMaskUsable(const QUrlQuery &query) {
            QJsonObject mask;
            const bool isTcpUsable = ReportXrayOnlyLinkKeys(query, XrayOnlyLinkLayer::Tcp, {}, &mask);
            const bool isUdpUsable = !mask.contains("udp"_L1) || ReportXrayOnlyLinkKeys(query, XrayOnlyLinkLayer::Udp, {u"vcn"_s});
            return isTcpUsable && isUdpUsable;
        }
    }

    namespace Checks {
        QString ShadowsocksMethod(const QString &method) {
            QStringList names;
            for (const auto &cipher : shadowsocksCiphers) names << cipher.name;
            return Validation::OneOf(method, names, Validation::Empty::Required);
        }

        QString ShadowsocksPassword(const QString &method, const QString &password) {
            if (method == "none"_L1) return {};
            const int bytes = cipherNamed(method).keyBytes;
            if (bytes == 0) return password.isEmpty() ? Validation::Required(password) : QString();
            const auto keys = password.split(u':');
            if (keys.size() == 1) return cipherKeyProblem(password, bytes);
            if (method == "2022-blake3-chacha20-poly1305"_L1) {
                return ValidationText::tr("2022-blake3-chacha20-poly1305 takes a single key; several keys joined with : need an AES 2022 method.");
            }
            for (qsizetype i = 0; i < keys.size(); ++i) {
                const auto message = cipherKeyProblem(keys.at(i), bytes);
                if (!message.isEmpty()) return ValidationText::tr("Item %1: %2").arg(QString::number(i + 1), message);
            }
            return {};
        }
    }

    bool shadowsocks::readLink(const Wire::LinkIn &given) {
        const auto plain = withPlainAddress(given.raw());
        if (plain.isEmpty()) {
            ParseDiag::Error(u"userinfo"_s, ValidationText::tr("The link is neither ss://method:password@host:port nor valid base64."));
            return false;
        }
        const Wire::LinkIn from(plain);
        if (!from.isValid()) return false;
        if (from.has(u"shadow-tls"_s)) {
            ParseDiag::Error(u"shadow-tls"_s, ShadowTlsInstead());
            return false;
        }
        Server::readLink(from);
        if (!readLogin(from)) return false;

        const auto disguise = ShadowsocksPlugin::FromText(from.text(u"plugin"_s));
        plugin = disguise.name;
        plugin_opts = from.has(u"plugin-opts"_s) ? from.text(u"plugin-opts"_s).trimmed() : disguise.options;
        if (plugin.isEmpty() && !hasNoStream(from)) return false;
        if (!isMaskUsable(from.query())) return false;
        shadowsocksSettings().read(*this, from);
        multiplex.readLink(from);
        return !server.isEmpty();
    }

    // "method:password", in base64 or not.
    bool shadowsocks::readLogin(const Wire::LinkIn &link) {
        auto [name, secret] = UserInfoPair(link.url());
        if (secret.isEmpty()) {
            const auto decoded = fromAnyBase64(link.url().userName());
            const auto colon = decoded.indexOf(u':');
            if (colon < 0) {
                // The value is not repeated: it may be the password alone.
                ParseDiag::Error(u"userinfo"_s, decoded.isEmpty() ? ValidationText::tr("The method and password are not valid base64.")
                                                                  : ValidationText::tr("The decoded userinfo must be method:password, for example aes-256-gcm:secret."));
                return false;
            }
            name = decoded.first(colon);
            secret = decoded.sliced(colon + 1);
        }
        method = cipherName(name);
        password = secret;
        return true;
    }

    void shadowsocks::readSettings(const QJsonObject &object, const QString &uotKey) {
        shadowsocksSettings().read(*this, object);
        // Older versions kept the options behind the name.
        const bool isTogether = plugin.contains(u';');
        const auto disguise = ShadowsocksPlugin::FromText(plugin);
        plugin = disguise.name;
        if (isTogether) plugin_opts = disguise.options;
        Wire::ReadPart(object, u"multiplex"_s, multiplex);

        // Either a switch or {enabled, version}.
        const auto udp = object.value(uotKey);
        uot = udp.isObject() ? udp["enabled"_L1].toBool() : udp.toBool(uot);
        const int version = udp["version"_L1].toInt();
        const bool isKnown = version >= 0 && version <= 2;
        uot_version = isKnown ? version : 0;
        if (!isKnown) {
            ParseDiag::Warn(u"udp_over_tcp.version"_s, ValidationText::tr("Unknown UDP over TCP version, so version 2 was used. Use 1 or 2."), QString::number(version));
        }
    }

    bool shadowsocks::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "shadowsocks"_L1) return false;
        Server::readSaved(object);
        readSettings(object, u"udp_over_tcp"_s);
        return true;
    }

    bool shadowsocks::readSip008(const QJsonObject &entry) {
        if (!Server::readSaved(entry)) return false;
        if (entry.contains("remarks"_L1)) name = entry.value("remarks"_L1).toString();
        // Panels add the transport of Xray under this name, and "tcp" would turn UDP off here.
        auto settings = entry;
        settings.remove("network"_L1);
        readSettings(settings, u"uot"_s);
        return !server.isEmpty();
    }

    bool shadowsocks::readClash(const clash::Entry &entry) {
        if (entry.type != "ss") return false;
        Server::readClash(entry);
        method = cipherName(QString::fromStdString(entry.cipher));
        password = QString::fromStdString(entry.password);
        network = Wire::NetworkFromClash(entry);
        multiplex.readClash(entry);

        const auto disguise = ShadowsocksPlugin::FromClash(entry);
        if (disguise) {
            plugin = disguise->name;
            plugin_opts = disguise->options;
        }
        if (!entry.udp_over_tcp) return disguise.has_value();
        const int version = entry.udp_over_tcp_version;
        if (version < 0 || version > 2) {
            ParseDiag::Error(u"udp-over-tcp-version"_s, ValidationText::tr("Unknown UDP over TCP version. Use 1 or 2."), QString::number(version));
            return false;
        }
        // There UDP takes the shared connections, unless they are for TCP only. The core would give those up instead.
        uot = !entry.smux.enabled || entry.smux.only_tcp;
        // A missing version is the first one there.
        if (uot) uot_version = std::max(version, 1);
        return disguise.has_value();
    }

    QString shadowsocks::link() const {
        Wire::LinkOut out(u"ss"_s, *this);
        const auto login = method + u':' + password;
        if (method.startsWith("2022-"_L1)) out.user(method, password);
        else out.user(QString::fromLatin1(login.toUtf8().toBase64(QByteArray::Base64UrlEncoding)));
        // The signs between its options have a meaning in a link as well.
        const auto disguise = plugin_opts.isEmpty() ? plugin : plugin + u';' + plugin_opts;
        if (!plugin.isEmpty()) out.query().addQueryItem(u"plugin"_s, QString::fromLatin1(QUrl::toPercentEncoding(disguise)));
        shadowsocksSettings().write(*this, out.query());
        multiplex.writeLink(out.query());
        return out.text();
    }

    QJsonObject shadowsocks::saved() const {
        auto object = Wire::Typed(u"shadowsocks"_s, Server::saved());
        shadowsocksSettings().write(*this, object);
        if (uot_version != 0) object.insert("udp_over_tcp"_L1, QJsonObject{{u"enabled"_s, uot}, {u"version"_s, uot_version}});
        else if (uot) object.insert("udp_over_tcp"_L1, true);
        Wire::WritePart(object, u"multiplex"_s, multiplex.saved());
        return object;
    }

    BuildResult shadowsocks::build() const {
        Wire::CoreObject core(u"shadowsocks"_s, Server::build());
        shadowsocksSettings().build(*this, core.fields());
        if (uot) core.fields().insert("udp_over_tcp"_L1, uot_version == 0 ? QJsonValue(true) : QJsonObject{{u"enabled"_s, true}, {u"version"_s, uot_version}});
        core.put(u"multiplex"_s, multiplex.build());
        return core.result();
    }

    QString shadowsocks::typeName() const {
        return u"Shadowsocks"_s;
    }

    SecurityInfo shadowsocks::security() const {
        const auto level = method.isEmpty() ? SecurityLevel::None : cipherNamed(method).level;
        const auto label = level == SecurityLevel::None ? QObject::tr("Raw") : level == SecurityLevel::Weak ? QObject::tr("Weak Cipher") : QObject::tr("Encrypted");
        return {.label = label, .level = level};
    }

    void shadowsocks::check(Validation::Issues &into) const {
        using Validation::Severity;
        const auto report = [&into](Severity severity, const QString &field, const QString &message, const QString &value = {}) {
            if (!message.isEmpty()) into.append({severity, field, message, value});
            return message.isEmpty();
        };
        Server::check(into);
        shadowsocksSettings().check(*this, into);
        const bool hasServer = !server.trimmed().isEmpty();
        if (!hasServer || server_port == 0) {
            report(Severity::Warning, hasServer ? u"server_port"_s : u"server"_s,
                   ValidationText::tr("Without a server address and port, this profile works only as the last hop of a chain, after a ShadowTLS profile."));
        }
        if (report(Severity::Error, u"method"_s, Checks::ShadowsocksMethod(method), method)) {
            report(Severity::Error, u"password"_s, Checks::ShadowsocksPassword(method, password));
        }
        if (report(Severity::Error, u"plugin"_s, Checks::ShadowsocksPluginName(plugin), plugin)) {
            report(Severity::Error, u"plugin_opts"_s, Checks::ShadowsocksPluginOptions({plugin, plugin_opts}), plugin_opts);
        }
        if (uot && multiplex.enabled.value_or(false)) {
            report(Severity::Warning, u"multiplex"_s, ValidationText::tr("sing-box ignores multiplex while UDP over TCP is on."));
        }
    }
} // namespace Configs
