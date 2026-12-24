// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/openconnect.h"

#include <QUrl>

#include "include/base/Net.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/parts/VpnSettings.h"
#include "include/session/Credentials.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // The core has the same names for all of them. A rule here is one that the import drops a value for.
        const Wire::Table<openconnect> &openConnectSettings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const Wire::Table<openconnect> table{
                Setting("flavor", &openconnect::flavor).trimmed().must(Rules::OneOf({u"anyconnect"_s, u"gp"_s, u"fortinet"_s, u"f5"_s, u"pulse"_s, u"nc"_s})),
                Setting("username", &openconnect::username),
                Setting("password", &openconnect::password),
                Setting("auth_group", &openconnect::auth_group),
                Setting("cookie", &openconnect::cookie),
                Setting("reported_os", &openconnect::reported_os).trimmed(),
                Setting("user_agent", &openconnect::user_agent),
                Setting("version", &openconnect::version),
                Setting("local_hostname", &openconnect::local_hostname),
                Setting("no_udp", &openconnect::no_udp),
                Setting("dtls_local_port", &openconnect::dtls_local_port).may(Checks::SparePort),
                Setting("compression_disabled", &openconnect::compression_disabled),
                Setting("compression_mode", &openconnect::compression_mode).trimmed().may(Rules::OneOf({u"stateless"_s, u"all"_s})),
                Setting("ipv6_disabled", &openconnect::ipv6_disabled),
                Setting("http_keepalive_disabled", &openconnect::http_keepalive_disabled),
                Setting("xml_post_disabled", &openconnect::xml_post_disabled),
                Setting("external_auth_disabled", &openconnect::external_auth_disabled),
                Setting("password_authentication_disabled", &openconnect::password_authentication_disabled),
                Setting("tcp_keep_alive_enabled", &openconnect::tcp_keep_alive_enabled),
                Setting("pfs", &openconnect::pfs),
                Setting("allow_insecure_crypto", &openconnect::allow_insecure_crypto),
                Setting("mtu", &openconnect::mtu).may(Rules::Int(0, 65535)),
                Setting("base_mtu", &openconnect::base_mtu).may(Rules::Int(0, 65535)),
                Setting("dpd_interval", &openconnect::dpd_interval).trimmed().may(Rules::Duration()),
                Setting("reconnect_timeout", &openconnect::reconnect_timeout).trimmed().may(Rules::Duration()),
                Setting("trojan_interval", &openconnect::trojan_interval).trimmed().may(Rules::Duration()),
                Setting("queue_length", &openconnect::queue_length),
                Setting("system", &openconnect::system),
                Setting("name", &openconnect::interface_name),
                Setting("udp_timeout", &openconnect::udp_timeout).trimmed().may(Rules::Duration()),
                Setting("udp_mapping", &openconnect::udp_mapping),
                Setting("udp_filtering", &openconnect::udp_filtering),
                Setting("udp_nat_max", &openconnect::udp_nat_max),
            };
            return table;
        }

        const Wire::Table<OpenConnectTLS> &openConnectTlsSettings() {
            using Wire::Setting;
            using Tls = OpenConnectTLS;
            static const Wire::Table<Tls> table(u"tls"_s, {
                Setting("insecure", &Tls::insecure),
                Setting("server_name", &Tls::server_name).must(Configs::Checks::ServerName).asHost(),
                Setting("peer_fingerprint", &Tls::peer_fingerprint).lines(),
                Setting("system_trust_disabled", &Tls::system_trust_disabled),
                Setting("certificate_authority", &Tls::certificate_authority).lines(),
                Setting("certificate_authority_path", &Tls::certificate_authority_path),
                Setting("client_certificate", &Tls::client_certificate).lines(),
                Setting("client_certificate_path", &Tls::client_certificate_path),
                Setting("client_key", &Tls::client_key).lines(),
                Setting("client_key_path", &Tls::client_key_path),
                Setting("client_key_password", &Tls::client_key_password),
                Setting("mca_certificate", &Tls::mca_certificate).lines(),
                Setting("mca_certificate_path", &Tls::mca_certificate_path),
                Setting("mca_key", &Tls::mca_key).lines(),
                Setting("mca_key_path", &Tls::mca_key_path),
                Setting("mca_key_password", &Tls::mca_key_password),
            });
            return table;
        }

        const Wire::Table<OpenConnectToken> &openConnectTokenSettings() {
            using Wire::Setting;
            static const Wire::Table<OpenConnectToken> table(u"token"_s, {
                Setting("mode", &OpenConnectToken::mode).trimmed(),
                Setting("secret", &OpenConnectToken::secret),
                Setting("secret_path", &OpenConnectToken::secret_path),
                Setting("pin", &OpenConnectToken::pin),
                Setting("password", &OpenConnectToken::password),
                Setting("device_id", &OpenConnectToken::device_id),
            });
            return table;
        }

        const Wire::Table<OpenConnectMobile> &openConnectMobileSettings() {
            using Wire::Setting;
            static const Wire::Table<OpenConnectMobile> table(u"mobile"_s, {
                Setting("platform_version", &OpenConnectMobile::platform_version),
                Setting("device_type", &OpenConnectMobile::device_type),
                Setting("device_unique_id", &OpenConnectMobile::device_unique_id),
            });
            return table;
        }

        const Wire::Table<OpenConnectWrapper> &openConnectWrapperSettings() {
            static const Wire::Table<OpenConnectWrapper> table{Wire::Setting("wrapper_path", &OpenConnectWrapper::wrapper_path)};
            return table;
        }

        const Wire::Table<OpenConnectTNCC> &openConnectTnccSettings() {
            using Wire::Setting;
            static const Wire::Table<OpenConnectTNCC> table(u"tncc"_s, {
                Setting("wrapper_path", &OpenConnectTNCC::wrapper_path),
                Setting("device_id", &OpenConnectTNCC::device_id),
                Setting("user_agent", &OpenConnectTNCC::user_agent),
                Setting("machine_identification_enabled", &OpenConnectTNCC::machine_identification_enabled),
            });
            return table;
        }

        const Wire::Table<OpenConnectTNCCCertificate> &openConnectTnccCertificateSettings() {
            using Wire::Setting;
            static const Wire::Table<OpenConnectTNCCCertificate> table(u"tncc.certificates"_s, {
                Setting("certificate", &OpenConnectTNCCCertificate::certificate).lines(),
                Setting("certificate_path", &OpenConnectTNCCCertificate::certificate_path),
            });
            return table;
        }

        const Wire::Table<OpenConnectFortinetHostCheck> &openConnectFortinetSettings() {
            using Wire::Setting;
            static const Wire::Table<OpenConnectFortinetHostCheck> table(u"fortinet_host_check"_s, {
                Setting("hostcheck", &OpenConnectFortinetHostCheck::hostcheck),
                Setting("check_virtual_desktop", &OpenConnectFortinetHostCheck::check_virtual_desktop),
            });
            return table;
        }

        const Wire::Table<OpenConnectFormEntry> &openConnectFormSettings() {
            using Wire::Setting;
            static const Wire::Table<OpenConnectFormEntry> table(u"form_entries"_s, {
                Setting("form_id", &OpenConnectFormEntry::form_id),
                Setting("submission_key", &OpenConnectFormEntry::submission_key),
                Setting("name", &OpenConnectFormEntry::name),
                Setting("value", &OpenConnectFormEntry::value),
                Setting("promote", &OpenConnectFormEntry::promote),
            });
            return table;
        }

        template <typename Part>
        QJsonObject openConnectPart(const Part &part, const Wire::Table<Part> &table) {
            QJsonObject object;
            table.write(part, object);
            return object;
        }

        QJsonObject savedToken(const OpenConnectToken &token) {
            if (token.mode.isEmpty()) return {};
            auto object = openConnectPart(token, openConnectTokenSettings());
            if (token.counter > 0) object.insert("counter"_L1, token.counter);
            return object;
        }

        // The core is given all three as soon as there is one, so that it can say what is missing.
        QJsonObject savedMobile(const OpenConnectMobile &mobile) {
            if (mobile.platform_version.isEmpty() && mobile.device_type.isEmpty() && mobile.device_unique_id.isEmpty()) return {};
            return {{u"platform_version"_s, mobile.platform_version}, {u"device_type"_s, mobile.device_type}, {u"device_unique_id"_s, mobile.device_unique_id}};
        }

        QJsonObject savedTncc(const OpenConnectTNCC &tncc) {
            auto object = openConnectPart(tncc, openConnectTnccSettings());
            WriteParts<OpenConnectTNCCCertificate>(object, u"certificates"_s, tncc.certificates, [](const OpenConnectTNCCCertificate &certificate) {
                return openConnectPart(certificate, openConnectTnccCertificateSettings());
            });
            return object;
        }

        QJsonObject savedFormEntry(const OpenConnectFormEntry &entry) {
            const bool isFindable = !entry.submission_key.isEmpty() || (!entry.form_id.isEmpty() && !entry.name.isEmpty());
            return isFindable ? openConnectPart(entry, openConnectFormSettings()) : QJsonObject();
        }
    }

    bool openconnect::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "openconnect"_L1) return false;
        Server::readSaved(object);
        // The core's own configuration has the whole address here. Profiles have the path under its own key.
        SetServerUrl(object.value("server"_L1).toString());
        if (object.contains("server_path"_L1)) server_path = object.value("server_path"_L1).toString();

        openConnectSettings().read(*this, object);
        // The rule needs the flavor.
        if (ParseDiag::Active() && !AcceptOptional(u"reported_os"_s, reportedOsProblem(), reported_os)) reported_os.clear();

        const auto part = [&object](QLatin1String key) { return object.value(key).toObject(); };
        openConnectTlsSettings().read(*tls, part("tls"_L1));
        const auto soft = part("token"_L1);
        openConnectTokenSettings().read(*token, soft);
        if (soft.contains("counter"_L1)) token->counter = soft.value("counter"_L1).toInteger();
        openConnectMobileSettings().read(*mobile, part("mobile"_L1));
        openConnectWrapperSettings().read(*csd, part("csd"_L1));
        openConnectWrapperSettings().read(*hip, part("hip"_L1));
        openConnectTnccSettings().read(*tncc, part("tncc"_L1));
        ReadParts(part("tncc"_L1), u"certificates"_s, openConnectTnccCertificateSettings(), tncc->certificates);
        openConnectFortinetSettings().read(*fortinet_host_check, part("fortinet_host_check"_L1));
        ReadParts(object, u"form_entries"_s, openConnectFormSettings(), form_entries);

        if (object.contains("otp_profile_id"_L1)) otp_profile_id = object.value("otp_profile_id"_L1).toInt();
        if (object.contains("only_advertised_routes"_L1)) only_advertised_routes = object.value("only_advertised_routes"_L1).toBool();
        ReadTunnelDns(object, tunnel_dns);
        return true;
    }

    // What the profile and the core's configuration have alike.
    void openconnect::writeSettings(QJsonObject &into) const {
        openConnectSettings().write(*this, into);
        Wire::WritePart(into, u"tls"_s, openConnectPart(*tls, openConnectTlsSettings()));
        Wire::WritePart(into, u"token"_s, savedToken(*token));
        Wire::WritePart(into, u"mobile"_s, savedMobile(*mobile));
        Wire::WritePart(into, u"csd"_s, openConnectPart(*csd, openConnectWrapperSettings()));
        Wire::WritePart(into, u"hip"_s, openConnectPart(*hip, openConnectWrapperSettings()));
        Wire::WritePart(into, u"tncc"_s, savedTncc(*tncc));
        if (!fortinet_host_check->hostcheck.isEmpty()) {
            into.insert("fortinet_host_check"_L1, openConnectPart(*fortinet_host_check, openConnectFortinetSettings()));
        }
        WriteParts(into, u"form_entries"_s, form_entries, savedFormEntry);
    }

    QJsonObject openconnect::saved() const {
        auto object = Wire::Typed(u"openconnect"_s, Server::saved());
        if (!server_path.isEmpty()) object.insert("server_path"_L1, server_path);
        writeSettings(object);
        if (otp_profile_id >= 0) object.insert("otp_profile_id"_L1, otp_profile_id);
        object.insert("only_advertised_routes"_L1, only_advertised_routes);
        object.insert("tunnel_dns"_L1, tunnel_dns);
        return object;
    }

    BuildResult openconnect::build() const {
        Wire::CoreObject core(u"openconnect"_s, Server::build());
        auto &object = core.fields();
        if (!name.isEmpty()) object.insert("tag"_L1, name);
        object.remove("server_port"_L1);
        if (!server.isEmpty()) object.insert("server"_L1, shownAddress());
        writeSettings(object);

        // The core compares the lines as they are.
        auto security = object.value("tls"_L1).toObject();
        const auto pins = FilledLines(tls->peer_fingerprint);
        if (pins.isEmpty()) security.remove("peer_fingerprint"_L1);
        else security.insert("peer_fingerprint"_L1, QJsonArray::fromStringList(pins));
        object.remove("tls"_L1);
        Wire::WritePart(object, u"tls"_s, security);

        const auto login = Session::CredentialsOf(profile_id, {username, password});
        const auto code = Session::TakeOtpCode(otp_profile_id);
        const auto putLogin = [&](const QString &key, const QString &text) {
            if (text.isEmpty()) object.remove(key);
            else object.insert(key, Session::WithOtp(text, code));
        };
        putLogin(u"username"_s, login.user);
        putLogin(u"password"_s, login.password);

        const auto withCode = [&code](QJsonObject part, std::initializer_list<QLatin1String> keys) {
            for (const auto key : keys) {
                if (part.contains(key)) part.insert(key, Session::WithOtp(part.value(key).toString(), code));
            }
            return part;
        };
        if (!token->mode.isEmpty()) object.insert("token"_L1, withCode(object.value("token"_L1).toObject(), {"pin"_L1, "password"_L1}));

        // The core gives the same answer to a form every time, so a code in it would be used again when it is long over.
        // Without the entry the core asks, and the program answers with a new code. A check has nobody who answers.
        const bool isAnsweredLive = otp_profile_id >= 0 && !Session::IsCheckBuild();
        QJsonArray entries;
        const auto written = object.take("form_entries"_L1).toArray();
        for (const auto &item : written) {
            const auto entry = item.toObject();
            const bool isForCode = entry.value("value"_L1).toString().contains(Session::OtpPlaceholder);
            if (!isAnsweredLive || !isForCode) entries.append(withCode(entry, {"value"_L1}));
        }
        if (!entries.isEmpty()) object.insert("form_entries"_L1, entries);
        return core.result();
    }

    void openconnect::check(Validation::Issues &into) const {
        Server::check(into);
        openConnectSettings().check(*this, into);
        openConnectTlsSettings().check(*tls, into);
        checkConnection(into);
        checkFiles(into);
        checkSignIn(into);
    }

    void openconnect::SetServerUrl(const QString &url) {
        auto text = url.trimmed();
        if (text.isEmpty()) return;
        // An IPv6 address needs its brackets before QUrl can read it.
        if (!text.contains("://"_L1)) text = "https://"_L1 + WrapIPV6Host(text);
        const QUrl parsed(text);
        if (!parsed.isValid() || parsed.host().isEmpty()) return;
        server = parsed.host(QUrl::FullyEncoded);
        if (parsed.port() > 0) server_port = parsed.port();
        // It goes back into an address, where %3F and %2F must not become ? and /.
        server_path = parsed.path(QUrl::EncodeDelimiters);
        if (server_path == "/"_L1) server_path.clear();
    }

    QString openconnect::shownAddress() const {
        if (server.isEmpty()) return {};
        auto url = WrapIPV6Host(server);
        if (server_port > 0 && server_port != 443) url += u':' + QString::number(server_port);
        if (!server_path.isEmpty() && !server_path.startsWith(u'/')) url += u'/';
        return url + server_path;
    }

    // The core still looks at the fingerprint when everything else is allowed.
    SecurityInfo openconnect::security() const {
        if (tls->insecure && tls->peer_fingerprint.isEmpty()) return {.label = QObject::tr("Insecure TLS"), .level = SecurityLevel::Weak};
        return {.label = QObject::tr("TLS"), .level = SecurityLevel::Secure};
    }

    void openconnect::keepName(const QString &name) {
        if (tls->server_name.isEmpty()) tls->server_name = name;
    }
} // namespace Configs
