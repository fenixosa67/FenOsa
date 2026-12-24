// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/openvpn.h"

#include "include/base/Json.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/files/VpnFiles.h"
#include "include/configs/parts/VpnSettings.h"
#include "include/session/Credentials.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        namespace Rules = Validation::Rules;
        using Validation::Family;

        // The core has the same names for all of them. The import leaves out only what the connection can do without.
        const Wire::Table<openvpn> &openVpnSettings() {
            using Wire::Setting;
            static const Wire::Table<openvpn> table{
                Setting("mode", &openvpn::mode).trimmed().must(Rules::OneOf({u"tls"_s, u"static_key"_s})),
                Setting("network", &openvpn::network).trimmed().must(Rules::OneOf(openvpnNetworks)),
                Setting("remote_random", &openvpn::remote_random),
                Setting("username", &openvpn::username),
                Setting("password", &openvpn::password),
                Setting("auth_retry", &openvpn::auth_retry).trimmed().must(Rules::OneOf({u"none"_s, u"nointeract"_s, u"interact"_s})),
                Setting("static_challenge", &openvpn::static_challenge),
                Setting("static_challenge_echo", &openvpn::static_challenge_echo),
                Setting("static_key", &openvpn::static_key).lines(),
                Setting("static_key_path", &openvpn::static_key_path),
                Setting("key_direction", &openvpn::key_direction).trimmed().must(Rules::OneOf({u"server"_s, u"client"_s})),
                Setting("cipher", &openvpn::cipher).must(Checks::OpenVPNCipherName),
                Setting("data_ciphers", &openvpn::data_ciphers).lines(),
                Setting("data_ciphers_fallback", &openvpn::data_ciphers_fallback).trimmed().may(Checks::OpenVPNCipherName),
                Setting("auth", &openvpn::auth).must(Checks::OpenVPNDigest),
                Setting("address", &openvpn::address).lines(),
                Setting("peer_address", &openvpn::peer_address).must(Rules::Ip(Family::V4, Validation::Empty::Allowed)),
                Setting("peer_address_ipv6", &openvpn::peer_address_ipv6).must(Rules::Ip(Family::V6, Validation::Empty::Allowed)),
                Setting("topology", &openvpn::topology).trimmed().must(Rules::OneOf({u"net30"_s, u"p2p"_s, u"subnet"_s})),
                Setting("route_no_pull", &openvpn::route_no_pull),
                Setting("routes", &openvpn::routes).lines(),
                Setting("route_gateway", &openvpn::route_gateway).trimmed().may(Rules::Ip(Family::Any, Validation::Empty::Allowed)),
                Setting("route_metric", &openvpn::route_metric),
                Setting("redirect_gateway", &openvpn::redirect_gateway),
                Setting("redirect_gateway_flags", &openvpn::redirect_gateway_flags).lines(),
                Setting("redirect_private", &openvpn::redirect_private),
                Setting("block_ipv6", &openvpn::block_ipv6),
                Setting("mtu", &openvpn::mtu),
                Setting("mss_fix", &openvpn::mss_fix),
                Setting("mss_fix_disabled", &openvpn::mss_fix_disabled),
                Setting("mss_fix_mode", &openvpn::mss_fix_mode).trimmed().must(Rules::OneOf({u"mtu"_s, u"fixed"_s})),
                Setting("fragment", &openvpn::fragment).may(Checks::OpenVPNFragment),
                Setting("replay_window", &openvpn::replay_window).may(Checks::OpenVPNReplayWindow),
                Setting("replay_window_time", &openvpn::replay_window_time).trimmed().may(Checks::OpenVPNReplayWindowTime),
                Setting("compression", &openvpn::compression),
                Setting("compression_lzo", &openvpn::compression_lzo),
                Setting("allow_compression", &openvpn::allow_compression),
                Setting("ping_interval", &openvpn::ping_interval).trimmed().may(Checks::OpenVPNPingInterval),
                Setting("ping_restart", &openvpn::ping_restart).trimmed().may(Checks::OpenVPNPingInterval),
                Setting("ping_restart_disabled", &openvpn::ping_restart_disabled),
                Setting("renegotiate_interval", &openvpn::renegotiate_interval).trimmed().may(Checks::OpenVPNInterval),
                Setting("renegotiate_disabled", &openvpn::renegotiate_disabled),
                Setting("tls_timeout", &openvpn::tls_timeout).trimmed().may(Checks::OpenVPNInterval),
                Setting("handshake_window", &openvpn::handshake_window).trimmed().may(Checks::OpenVPNInterval),
                Setting("explicit_exit_notify", &openvpn::explicit_exit_notify),
                Setting("system", &openvpn::system),
                Setting("name", &openvpn::interface_name),
                // The core also takes a number of seconds.
                Setting("udp_timeout", &openvpn::udp_timeout).trimmed().may(Rules::Duration()).taken([](const QJsonValue &value) {
                    return value.toInteger() > 0 ? QString::number(value.toInteger()) + u's' : value.toString();
                }),
                Setting("udp_mapping", &openvpn::udp_mapping),
                Setting("udp_filtering", &openvpn::udp_filtering),
                Setting("udp_nat_max", &openvpn::udp_nat_max),
            };
            return table;
        }

        const Wire::Table<OpenVPNTLS> &openVpnTlsSettings() {
            using Wire::Setting;
            using Tls = OpenVPNTLS;
            const auto version = Rules::OneOf({u"1.0"_s, u"1.1"_s, u"1.2"_s, u"1.3"_s});
            static const Wire::Table<Tls> table(u"tls"_s, {
                Setting("certificate", &Tls::certificate).lines(),
                Setting("certificate_path", &Tls::certificate_path),
                Setting("peer_fingerprint", &Tls::peer_fingerprint).lines(),
                Setting("crl_path", &Tls::crl_path),
                Setting("server_name", &Tls::server_name),
                Setting("server_name_type", &Tls::server_name_type).trimmed().must(Rules::OneOf({u"subject"_s, u"name"_s, u"name-prefix"_s})),
                Setting("remote_certificate_ku", &Tls::remote_certificate_ku).lines(),
                Setting("remote_certificate_eku", &Tls::remote_certificate_eku).must(Checks::OpenVPNExtendedKeyUsage),
                Setting("remote_certificate_tls", &Tls::remote_certificate_tls).trimmed().must(Rules::OneOf({u"server"_s, u"client"_s, u"none"_s})),
                Setting("ns_certificate_type", &Tls::ns_certificate_type).trimmed().must(Rules::OneOf({u"server"_s, u"client"_s})),
                Setting("certificate_profile", &Tls::certificate_profile).trimmed()
                    .must(Rules::OneOf({u"legacy"_s, u"preferred"_s, u"insecure"_s, u"suiteb"_s})),
                Setting("client_certificate", &Tls::client_certificate).lines(),
                Setting("client_certificate_path", &Tls::client_certificate_path),
                Setting("client_key", &Tls::client_key).lines(),
                Setting("client_key_path", &Tls::client_key_path),
                Setting("version_min", &Tls::version_min).trimmed().must(version),
                Setting("version_max", &Tls::version_max).trimmed().must(version),
                // Without them the core offers its own choice.
                Setting("cipher", &Tls::cipher).trimmed().may(Checks::OpenVPNTlsCipher),
                Setting("groups", &Tls::groups).trimmed().may(Checks::OpenVPNTlsGroups),
            });
            return table;
        }

        const Wire::Table<OpenVPNControlWrap> &openVpnWrapSettings() {
            using Wire::Setting;
            static const Wire::Table<OpenVPNControlWrap> table(u"tls.control_wrap"_s, {
                Setting("type", &OpenVPNControlWrap::type).trimmed(),
                Setting("key", &OpenVPNControlWrap::key).lines(),
                Setting("key_path", &OpenVPNControlWrap::key_path),
                Setting("direction", &OpenVPNControlWrap::direction).trimmed(),
            });
            return table;
        }

        const Wire::Table<OpenVPNRemote> &openVpnRemoteSettings() {
            using Wire::Setting;
            static const Wire::Table<OpenVPNRemote> table(u"servers"_s, {
                Setting("server", &OpenVPNRemote::server),
                Setting("server_port", &OpenVPNRemote::server_port),
                Setting("network", &OpenVPNRemote::network).trimmed(),
            });
            return table;
        }

        const Wire::Table<OpenVPNPullFilter> &openVpnFilterSettings() {
            using Wire::Setting;
            static const Wire::Table<OpenVPNPullFilter> table(u"pull_filters"_s, {
                Setting("action", &OpenVPNPullFilter::action).trimmed(),
                Setting("text", &OpenVPNPullFilter::text),
            });
            return table;
        }

        // The blocks of a file come with their empty lines, which neither a profile nor the core has a use for.
        template <typename Part>
        void writeFilled(const Wire::Table<Part> &table, const Part &part, QJsonObject &into) {
            QJsonObject object;
            table.write(part, object);
            for (auto field = object.constBegin(); field != object.constEnd(); ++field) {
                if (!field->isArray()) into.insert(field.key(), *field);
                else if (const auto lines = QListStr2QJsonArray(QJsonArray2QListString(field->toArray())); !lines.isEmpty()) into.insert(field.key(), lines);
            }
        }

        QJsonObject savedRemote(const OpenVPNRemote &remote) {
            QJsonObject object;
            openVpnRemoteSettings().write(remote, object);
            return object;
        }

        QJsonObject savedPullFilter(const OpenVPNPullFilter &filter) {
            if (filter.action.isEmpty() && filter.text.isEmpty()) return {};
            return {{u"action"_s, filter.action}, {u"text"_s, filter.text}};
        }

        QJsonObject savedOpenVpnTls(const OpenVPNTLS &tls) {
            QJsonObject object, wrap;
            writeFilled(openVpnTlsSettings(), tls, object);
            if (!tls.control_wrap->type.isEmpty()) writeFilled(openVpnWrapSettings(), *tls.control_wrap, wrap);
            Wire::WritePart(object, u"control_wrap"_s, wrap);
            return object;
        }

        // Without the blank ones, and at import without those that the core would refuse.
        QStringList usableItems(const QStringList &items, const QString &field, const Validation::Rule &rule) {
            auto usable = FilledLines(items);
            if (ParseDiag::Active()) usable.removeIf([&](const QString &item) { return !AcceptOptional(field, rule(item), item); });
            return usable;
        }

        // Rewrites a text, or every text of a list, if there is one under the key.
        void respell(QJsonObject &object, QLatin1String key, QString (*spell)(const QString &)) {
            const auto old = object.value(key);
            if (old.isString()) object.insert(key, spell(old.toString()));
            if (!old.isArray()) return;
            QStringList items;
            for (const auto &item : JsonStringList(old, key)) items << spell(item);
            items.removeAll(QString());
            if (items.isEmpty()) object.remove(key);
            else object.insert(key, QJsonArray::fromStringList(items));
        }

        QString inCapitals(const QString &name) {
            return name.trimmed().toUpper();
        }

        void putLoginText(QJsonObject &into, QLatin1String key, const QString &text) {
            if (text.isEmpty()) into.remove(key);
            else into.insert(key, text);
        }

        // The entry of a Clash subscription as an .ovpn file: mihomo's settings are the directives of one.
        QString ovpnFileOf(const clash::Entry &entry) {
            const auto text = [](const std::string &value) { return QString::fromStdString(value).remove(u'\r').trimmed(); };
            const auto number = [](int value) { return value > 0 ? QString::number(value) : QString(); };
            QStringList lines{u"client"_s};
            const auto directive = [&lines](QLatin1String name, const QString &value) {
                if (!value.isEmpty()) lines << name + u' ' + value;
            };
            const auto block = [&lines](QLatin1String name, const QString &body) {
                if (!body.isEmpty()) lines << u"<%1>\n"_s.arg(name) + body + u"\n</%1>"_s.arg(name);
            };

            directive("remote"_L1, text(entry.server) + u' ' + QString::number(entry.port > 0 ? int(entry.port) : 1194));
            directive("proto"_L1, text(entry.proto));
            directive("dev"_L1, text(entry.dev));
            directive("cipher"_L1, text(entry.cipher));
            QStringList ciphers;
            for (const auto &cipher : entry.data_ciphers) ciphers << text(cipher);
            directive("data-ciphers"_L1, FilledLines(ciphers).join(u':'));
            directive("data-ciphers-fallback"_L1, text(entry.data_ciphers_fallback));
            // Where nothing is said, mihomo is not OpenVPN: it takes SHA256, and "no" turns the frames of LZO off altogether.
            const auto digest = text(entry.auth);
            directive("auth"_L1, digest.isEmpty() ? u"SHA256"_s : digest);
            const auto lzo = text(entry.comp_lzo).toLower();
            if (lzo == "yes"_L1 || lzo == "adaptive"_L1) directive("comp-lzo"_L1, lzo);

            block("ca"_L1, text(entry.ca));
            block("cert"_L1, text(entry.cert));
            block("key"_L1, text(entry.key));
            block("tls-auth"_L1, text(entry.tls_auth));
            directive("key-direction"_L1, text(entry.key_direction));
            block("tls-crypt"_L1, text(entry.tls_crypt));
            block("tls-crypt-v2"_L1, text(entry.tls_crypt_v2));

            directive("ping"_L1, number(entry.ping));
            directive("ping-restart"_L1, number(entry.ping_restart));
            directive("tun-mtu"_L1, number(entry.mtu));
            return lines.join(u'\n');
        }
    }

    bool openvpn::readSaved(const QJsonObject &object) {
        const auto type = object.value("type"_L1).toString();
        if (type != "openvpn"_L1 && type != "openvpn-client"_L1) return false;
        Server::readSaved(object);
        ReadParts(object, u"servers"_s, openVpnRemoteSettings(), servers);
        ReadParts(object, u"pull_filters"_s, openVpnFilterSettings(), pull_filters);

        openVpnSettings().read(*this, object);
        data_ciphers = usableItems(data_ciphers, u"data_ciphers"_s, Checks::OpenVPNCipherName);
        routes = usableItems(routes, u"routes"_s, Rules::Cidr());
        if (object.contains("renegotiate_bytes"_L1)) renegotiate_bytes = object.value("renegotiate_bytes"_L1).toInteger();
        if (object.contains("renegotiate_packets"_L1)) renegotiate_packets = object.value("renegotiate_packets"_L1).toInteger();

        const auto security = object.value("tls"_L1).toObject();
        openVpnTlsSettings().read(*tls, security);
        openVpnWrapSettings().read(*tls->control_wrap, security.value("control_wrap"_L1).toObject());

        if (object.contains("otp_profile_id"_L1)) otp_profile_id = object.value("otp_profile_id"_L1).toInt();
        if (object.contains("only_advertised_routes"_L1)) only_advertised_routes = object.value("only_advertised_routes"_L1).toBool();
        ReadTunnelDns(object, tunnel_dns);
        return true;
    }

    bool openvpn::readClash(const clash::Entry &entry) {
        if (entry.type != "openvpn") return false;
        QStringList problems;
        const bool isRead = ParseOvpnConfig(ovpnFileOf(entry), *this, &problems);
        // After a refusal the last one is the reason for it.
        const auto reason = isRead || problems.isEmpty() ? QString() : problems.takeLast();
        for (const auto &problem : std::as_const(problems)) ParseDiag::Warn({}, problem);
        if (!reason.isEmpty()) ParseDiag::Error({}, reason);
        if (!isRead) return false;

        const auto take = [](QString &into, const std::string &value) {
            if (!value.empty()) into = QString::fromStdString(value);
        };
        take(name, entry.name);
        take(username, entry.username);
        take(password, entry.password);
        return true;
    }

    // What the profile and the core's configuration have alike.
    void openvpn::writeSettings(QJsonObject &into) const {
        writeFilled(openVpnSettings(), *this, into);
        WriteParts(into, u"servers"_s, servers, savedRemote);
        WriteParts(into, u"pull_filters"_s, pull_filters, savedPullFilter);
        if (renegotiate_bytes > 0) into.insert("renegotiate_bytes"_L1, renegotiate_bytes);
        if (renegotiate_packets > 0) into.insert("renegotiate_packets"_L1, renegotiate_packets);
        Wire::WritePart(into, u"tls"_s, savedOpenVpnTls(*tls));
    }

    QJsonObject openvpn::saved() const {
        auto object = Wire::Typed(u"openvpn"_s, Server::saved());
        writeSettings(object);
        if (otp_profile_id >= 0) object.insert("otp_profile_id"_L1, otp_profile_id);
        object.insert("only_advertised_routes"_L1, only_advertised_routes);
        object.insert("tunnel_dns"_L1, tunnel_dns);
        return object;
    }

    BuildResult openvpn::build() const {
        Wire::CoreObject core(u"openvpn-client"_s, Server::build());
        auto &object = core.fields();
        if (!name.isEmpty()) object.insert("tag"_L1, name);
        writeSettings(object);
        putLogin(object);

        // The core refuses one server beside a list of them, and a random choice without a list.
        if (servers.isEmpty()) {
            object.remove("remote_random"_L1);
        } else {
            object.remove("server"_L1);
            object.remove("server_port"_L1);
        }

        // It knows its names in one spelling only, and files often have another.
        for (const auto key : {"cipher"_L1, "data_ciphers"_L1, "data_ciphers_fallback"_L1, "auth"_L1}) respell(object, key, inCapitals);
        auto security = object.take("tls"_L1).toObject();
        respell(security, "groups"_L1, inCapitals);
        respell(security, "cipher"_L1, Checks::OpenVPNNormalizeTlsCipher);
        respell(security, "peer_fingerprint"_L1, Checks::OpenVPNNormalizeFingerprint);
        Wire::WritePart(object, u"tls"_s, security);
        return core.result();
    }

    // A one-time code must not stand in the configuration: the core would send it again with every new connection. So the core forgets the
    // login after each one and asks for it, and the program answers with a new code. Only a check has nobody who answers.
    void openvpn::putLogin(QJsonObject &into) const {
        const auto login = Session::CredentialsOf(profile_id, {username, password});
        const auto isForCode = [](const QString &text) { return text.contains(Session::OtpPlaceholder); };
        const bool isAnsweredLive = otp_profile_id >= 0 && !Session::IsCheckBuild();
        const bool isLoginAsked = isAnsweredLive && (isForCode(login.user) || isForCode(login.password));

        if (isLoginAsked || (isAnsweredLive && !static_challenge.isEmpty())) {
            into.insert("auth_nocache"_L1, true);
            // With "none", which a profile may still ask for, a refused login would be the end.
            if (auth_retry.isEmpty()) into.insert("auth_retry"_L1, u"interact"_s);
        }
        if (isLoginAsked) {
            into.insert("query_credentials"_L1, true);
            // The name only fills the question in. Beside a challenge the core would then ask for the answer alone and send it without a password.
            const bool isNameKnown = !isForCode(login.user) && static_challenge.isEmpty();
            putLoginText(into, "username"_L1, isNameKnown ? login.user : QString());
            into.remove("password"_L1);
            return;
        }

        const auto code = isAnsweredLive ? QString() : Session::TakeOtpCode(otp_profile_id);
        auto secret = Session::WithOtp(login.password, code);
        if (!code.isEmpty() && !static_challenge.isEmpty()) {
            // The answer to a challenge travels in one piece with the password.
            const auto encoded = [](const QString &text) { return QString::fromLatin1(text.toUtf8().toBase64()); };
            secret = u"SCRV1:"_s + encoded(secret) + u':' + encoded(code);
            into.remove("static_challenge"_L1);
            into.remove("static_challenge_echo"_L1);
        }
        putLoginText(into, "username"_L1, Session::WithOtp(login.user, code));
        putLoginText(into, "password"_L1, secret);
    }

    void openvpn::check(Validation::Issues &into) const {
        Server::check(into);
        openVpnSettings().check(*this, into);
        openVpnTlsSettings().check(*tls, into);
        checkLists(into);
        checkMode(into);
        if (isStaticKeyMode()) checkStaticKey(into);
        checkTls(into);
        checkSwitches(into);
    }

    void openvpn::dropForeign(Validation::Issues &issues) {
        DropOtpLink(otp_profile_id, issues);
    }

    void openvpn::moveTo(const QString &address, int port) {
        if (!servers.isEmpty()) {
            const auto &first = *servers.constFirst();
            if (first.server_port > 0) server_port = first.server_port;
            if (!first.network.isEmpty()) network = first.network;
        }
        servers.clear();
        remote_random = false;
        Server::moveTo(address, port);
    }

    bool openvpn::knowsServer() const {
        return !tls->certificate.isEmpty() || !tls->certificate_path.trimmed().isEmpty() || !tls->peer_fingerprint.isEmpty();
    }

    SecurityInfo openvpn::security() const {
        if (isStaticKeyMode()) return {.label = QObject::tr("Static Key"), .level = SecurityLevel::Weak};
        if (!knowsServer()) return {.label = QObject::tr("Unverified TLS"), .level = SecurityLevel::Weak};
        return {.label = QObject::tr("TLS"), .level = SecurityLevel::Secure};
    }
} // namespace Configs
