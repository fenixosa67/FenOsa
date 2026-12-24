// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/openvpn.h"
#include "include/configs/parts/VpnSettings.h"
#include "include/validation/ValidationText.h"

// What an OpenVPN server is warned about beyond the rules that single settings have. The core refuses all of it when it starts.
namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        QString openVpnHostProblem(const QString &text) {
            const auto host = text.trimmed();
            const bool isInBrackets = host.startsWith(u'[') || host.endsWith(u']');
            return isInBrackets ? ValidationText::tr("Write the IPv6 address without brackets.") : Validation::Host(host);
        }

        bool isLongerThanZero(const QString &time) {
            return Validation::ParseDurationNs(time.trimmed()).value_or(0) > 0;
        }

        // Among the settings that are given. Some have a value that says the same as none at all.
        bool isOpenVpnSettingUsed(const QJsonObject &given, const QString &path) {
            const auto dot = path.indexOf(u'.');
            const auto value = dot < 0 ? given.value(path) : given.value(path.first(dot)).toObject().value(path.sliced(dot + 1));
            if (value.isUndefined()) return false;
            if (path == "auth_retry"_L1) return value.toString() != "none"_L1;
            static const QStringList times{u"renegotiate_interval"_s, u"tls_timeout"_s, u"handshake_window"_s};
            return !times.contains(path) || Validation::ParseDurationNs(value.toString()) != 0;
        }

        // With a static key there is neither a login nor a handshake, and nothing comes from the server.
        const QStringList &unusedWithStaticKey() {
            static const QStringList paths{
                u"username"_s, u"password"_s, u"auth_retry"_s, u"static_challenge"_s, u"static_challenge_echo"_s,
                u"route_no_pull"_s, u"pull_filters"_s, u"data_ciphers"_s, u"data_ciphers_fallback"_s,
                u"renegotiate_interval"_s, u"renegotiate_disabled"_s, u"renegotiate_bytes"_s, u"renegotiate_packets"_s, u"tls_timeout"_s, u"handshake_window"_s,
                u"tls.server_name"_s, u"tls.server_name_type"_s, u"tls.certificate"_s, u"tls.certificate_path"_s, u"tls.client_certificate"_s,
                u"tls.client_certificate_path"_s, u"tls.client_key"_s, u"tls.client_key_path"_s, u"tls.peer_fingerprint"_s, u"tls.crl_path"_s,
                u"tls.remote_certificate_ku"_s, u"tls.remote_certificate_eku"_s, u"tls.remote_certificate_tls"_s, u"tls.certificate_profile"_s,
                u"tls.ns_certificate_type"_s, u"tls.version_min"_s, u"tls.version_max"_s, u"tls.cipher"_s, u"tls.groups"_s, u"tls.control_wrap"_s,
            };
            return paths;
        }

        QString openVpnWrapProblem(const OpenVPNControlWrap &wrap, bool isStaticKeyMode) {
            const bool hasKey = !wrap.key.isEmpty() || !wrap.key_path.trimmed().isEmpty();
            if (!wrap.type.isEmpty()) {
                const auto problem = Validation::OneOf(wrap.type, {u"tls_auth"_s, u"tls_crypt"_s, u"tls_crypt_v2"_s});
                return !problem.isEmpty() || hasKey ? problem : ValidationText::tr("The control channel wrap needs its key, pasted or as a file.");
            }
            if (!hasKey) return {};
            return isStaticKeyMode ? ValidationText::tr("Static key mode does not use the control channel wrap; clear its key.")
                                   : ValidationText::tr("Pick the control channel wrap type for this key: tls_auth, tls_crypt or tls_crypt_v2.");
        }

        QString openVpnWrapDirectionProblem(const OpenVPNControlWrap &wrap) {
            const auto problem = Validation::OneOf(wrap.direction, {u"server"_s, u"client"_s});
            if (!problem.isEmpty() || wrap.direction.isEmpty() || wrap.type == "tls_auth"_L1) return problem;
            return ValidationText::tr("The key direction applies only to tls_auth.");
        }

        // An address of the tunnel needs the one of the other end, of the same kind.
        QString openVpnTunnelProblem(const QStringList &own, bool hasPeer4, bool hasPeer6) {
            if (own.isEmpty()) return ValidationText::tr("Static key mode needs the tunnel address, for example 10.8.0.2/24.");
            bool hasOwn4 = false, hasOwn6 = false;
            for (const auto &address : own) {
                if (!Validation::Cidr(address).isEmpty()) return {}; // that is told of the address itself
                (address.contains(u':') ? hasOwn6 : hasOwn4) = true;
            }
            if (hasOwn4 && !hasPeer4) return ValidationText::tr("Add the IPv4 peer address for the IPv4 tunnel address.");
            if (hasOwn6 && !hasPeer6) return ValidationText::tr("Add the IPv6 peer address for the IPv6 tunnel address.");
            if (hasPeer4 && !hasOwn4) return ValidationText::tr("The IPv4 peer address needs an IPv4 tunnel address.");
            if (hasPeer6 && !hasOwn6) return ValidationText::tr("The IPv6 peer address needs an IPv6 tunnel address.");
            return {};
        }
    }

    void openvpn::checkLists(Validation::Issues &into) const {
        // Server::check() is content with brackets, the core is not.
        if (servers.isEmpty() && (server.startsWith(u'[') || server.endsWith(u']'))) ReportProblem(into, u"server"_s, openVpnHostProblem(server), server);
        for (qsizetype i = 0; i < servers.size(); ++i) {
            const auto &remote = *servers[i];
            const auto place = u"servers[%1]."_s.arg(i);
            const auto port = QString::number(remote.server_port);
            ReportProblem(into, place + "server"_L1, openVpnHostProblem(remote.server), remote.server);
            ReportProblem(into, place + "server_port"_L1, Validation::Port(port), port);
            ReportProblem(into, place + "network"_L1, Validation::OneOf(remote.network, openvpnNetworks), remote.network);
        }
        for (qsizetype i = 0; i < pull_filters.size(); ++i) {
            const auto &filter = *pull_filters[i];
            if (filter.action.isEmpty() && filter.text.isEmpty()) continue;
            const auto place = u"pull_filters[%1]."_s.arg(i);
            const auto problem = Validation::OneOf(filter.action, {u"accept"_s, u"ignore"_s, u"reject"_s}, Validation::Empty::Required);
            ReportProblem(into, place + "action"_L1, problem, filter.action);
            ReportProblem(into, place + "text"_L1, Validation::Required(filter.text));
        }
        ReportFirst(into, u"address"_s, address, Validation::Rules::Cidr());
        ReportFirst(into, u"routes"_s, routes, Validation::Rules::Cidr());
        ReportFirst(into, u"data_ciphers"_s, data_ciphers, Checks::OpenVPNCipherName);
        ReportFirst(into, u"tls.peer_fingerprint"_s, tls->peer_fingerprint, Checks::OpenVPNFingerprint);
        ReportFirst(into, u"tls.remote_certificate_ku"_s, tls->remote_certificate_ku, Checks::OpenVPNKeyUsage);
    }

    // The core takes nothing that belongs to the other mode.
    void openvpn::checkMode(Validation::Issues &into) const {
        QJsonObject given;
        writeSettings(given);
        const auto refuse = [&](const QStringList &paths, const QString &why) {
            for (const auto &path : paths) {
                if (isOpenVpnSettingUsed(given, path)) ReportProblem(into, path, why);
            }
        };
        if (isStaticKeyMode()) {
            refuse(unusedWithStaticKey(), ValidationText::tr("Static key mode does not use this setting; clear it or switch the mode to TLS."));
            return;
        }
        refuse({u"static_key"_s, u"static_key_path"_s}, ValidationText::tr("Only static key mode uses a static key; clear it or switch the mode to static_key."));
        refuse({u"key_direction"_s}, ValidationText::tr("Key direction applies only to static key mode; for tls_auth set the control channel wrap direction."));
        refuse({u"cipher"_s}, ValidationText::tr("Only static key mode uses Cipher; in TLS mode list the cipher under Data Ciphers."));
    }

    void openvpn::checkStaticKey(Validation::Issues &into) const {
        if (static_key.isEmpty() && static_key_path.isEmpty()) ReportProblem(into, u"static_key"_s, ValidationText::tr("Static key mode needs the static key, pasted or as a file."));
        ReportProblem(into, u"cipher"_s, cipher.trimmed().isEmpty() ? ValidationText::tr("Static key mode needs a cipher, for example AES-256-CBC.")
                                                                    : Checks::OpenVPNStaticCipher(cipher), cipher);
        ReportProblem(into, u"address"_s, openVpnTunnelProblem(address, !peer_address.trimmed().isEmpty(), !peer_address_ipv6.trimmed().isEmpty()));
    }

    void openvpn::checkTls(Validation::Issues &into) const {
        const auto &wrap = *tls->control_wrap;
        if (!isStaticKeyMode()) {
            if (!knowsServer()) {
                ReportProblem(into, u"tls.certificate"_s, ValidationText::tr("TLS mode needs the CA certificate or a peer fingerprint to verify the server."));
            }
            const bool hasCertificate = !tls->client_certificate.isEmpty() || !tls->client_certificate_path.isEmpty();
            const bool hasKey = !tls->client_key.isEmpty() || !tls->client_key_path.isEmpty();
            if (hasCertificate != hasKey) {
                ReportProblem(into, u"tls.client_certificate"_s, hasCertificate ? ValidationText::tr("Add the client key that belongs to this certificate.")
                                                                                : ValidationText::tr("Add the client certificate that belongs to this key."));
            }
        }
        ReportProblem(into, u"static_key"_s, Checks::VpnMaterialConflict(static_key, static_key_path));
        ReportProblem(into, u"tls.certificate"_s, Checks::VpnMaterialConflict(tls->certificate, tls->certificate_path));
        ReportProblem(into, u"tls.client_certificate"_s, Checks::VpnMaterialConflict(tls->client_certificate, tls->client_certificate_path));
        ReportProblem(into, u"tls.client_key"_s, Checks::VpnMaterialConflict(tls->client_key, tls->client_key_path));
        ReportProblem(into, u"tls.control_wrap.key"_s, Checks::VpnMaterialConflict(wrap.key, wrap.key_path));
        ReportProblem(into, u"tls.control_wrap.type"_s, openVpnWrapProblem(wrap, isStaticKeyMode()), wrap.type);
        ReportProblem(into, u"tls.control_wrap.direction"_s, openVpnWrapDirectionProblem(wrap), wrap.direction);

        if (!tls->remote_certificate_eku.trimmed().isEmpty() && !tls->remote_certificate_tls.isEmpty()) {
            ReportProblem(into, u"tls.remote_certificate_eku"_s, ValidationText::tr("Use either the remote certificate EKU or the remote certificate TLS role, not both."));
        }
        // An unknown version is told of by itself, so it counts as fitting here.
        static const QStringList versions{u"1.0"_s, u"1.1"_s, u"1.2"_s, u"1.3"_s};
        const auto least = versions.indexOf(tls->version_min.isEmpty() ? u"1.2"_s : tls->version_min), most = versions.indexOf(tls->version_max);
        if (most >= 0 && most < least) {
            ReportProblem(into, u"tls.version_max"_s, ValidationText::tr("The maximum TLS version is below the minimum, which is 1.2 unless set."), tls->version_max);
        }
    }

    // Something is turned off and set at the same time.
    void openvpn::checkSwitches(Validation::Issues &into) const {
        QString clamping;
        if (mss_fix_disabled && mss_fix > 0) clamping = ValidationText::tr("MSS clamping is disabled; clear the MSS fix value or enable it.");
        else if (mss_fix_disabled && !mss_fix_mode.isEmpty()) clamping = ValidationText::tr("MSS clamping is disabled; clear the MSS fix mode or enable it.");
        else if (mss_fix <= 0 && !mss_fix_mode.isEmpty()) clamping = ValidationText::tr("The MSS fix mode needs an MSS fix value.");
        ReportProblem(into, u"mss_fix"_s, clamping);

        if (ping_restart_disabled && isLongerThanZero(ping_restart)) {
            ReportProblem(into, u"ping_restart"_s, ValidationText::tr("Ping restart is disabled; clear the restart time or enable it."));
        }
        if (renegotiate_disabled && isLongerThanZero(renegotiate_interval)) {
            ReportProblem(into, u"renegotiate_interval"_s, ValidationText::tr("Renegotiation is disabled; clear the interval or enable it."));
        }
        // An import never brings the link to an entry along, so this is no more than a reminder.
        ReportWarning(into, u"username"_s, Checks::OtpPlaceholderUnbound(username, otp_profile_id));
        ReportWarning(into, u"password"_s, Checks::OtpPlaceholderUnbound(password, otp_profile_id));
    }
} // namespace Configs
