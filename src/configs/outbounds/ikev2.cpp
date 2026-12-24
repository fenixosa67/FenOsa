// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/ikev2.h"

#include <algorithm>

#include "include/base/Net.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/Ikev2Syntax.h"
#include "include/configs/parts/VpnSettings.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // The names are those of the core, except for the last three of the class, which it does not know.
        const Wire::Table<ikev2> &ikev2Settings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const auto withKey = [](const ikev2 &server) { return server.auth == kIKEv2AuthPsk; };
            static const auto withPassword = [](const ikev2 &server) { return server.auth == kIKEv2AuthEapMschapv2; };
            static const auto withCertificate = [](const ikev2 &server) { return server.auth == kIKEv2AuthCertificate; };
            static const Wire::Table<ikev2> table{
                Setting("transport", &ikev2::transport).trimmed().may(Rules::OneOf({u"udp"_s, u"udp_encapsulation"_s, u"tcp"_s})),
                Setting("nat_traversal_port", &ikev2::nat_traversal_port).may(Checks::SparePort),
                Setting("tcp_fallback", &ikev2::tcp_fallback),
                Setting("tcp_fallback_port", &ikev2::tcp_fallback_port).may(Checks::SparePort),
                Setting("pre_shared_key", &ikev2::pre_shared_key).when(withKey),
                Setting("username", &ikev2::username).when(withPassword),
                Setting("password", &ikev2::password).when(withPassword),
                Setting("client_certificate", &ikev2::client_certificate).lines().when(withCertificate),
                Setting("client_key", &ikev2::client_key).lines().when(withCertificate),
                Setting("local_id", &ikev2::local_id).trimmed().may(Checks::Ikev2Identity),
                Setting("remote_id", &ikev2::remote_id).trimmed().may(Checks::Ikev2Identity),
                Setting("certificate", &ikev2::certificate).lines(),
                Setting("ike_proposals", &ikev2::ike_proposals),
                Setting("esp_proposals", &ikev2::esp_proposals),
                Setting("post_quantum", &ikev2::post_quantum).trimmed().may(Rules::OneOf({u"preferred"_s, u"required"_s})),
                Setting("mtu", &ikev2::mtu).may(Rules::Int(0, 65535)),
                Setting("dpd_interval", &ikev2::dpd_interval).trimmed().may(Rules::Duration()),
                Setting("ike_lifetime", &ikev2::ike_lifetime).trimmed().may(Rules::Duration()),
                Setting("child_lifetime", &ikev2::child_lifetime).trimmed().may(Rules::Duration()),
            };
            return table;
        }

        const Wire::Table<ikev2> &ikev2EapSettings() {
            using Wire::Setting;
            static const Wire::Table<ikev2> table(u"eap_tls"_s, {
                Setting("identity", &ikev2::eap_identity).trimmed(),
                Setting("server_name", &ikev2::eap_server_name).trimmed().may(Configs::Checks::ServerName).asHost(),
                Setting("certificate", &ikev2::eap_certificate).lines(),
                Setting("client_certificate", &ikev2::client_certificate).lines(),
                Setting("client_key", &ikev2::client_key).lines(),
            });
            return table;
        }

        bool ikev2HasText(const QJsonObject &object, const QString &key) {
            return !object.value(key).toString().trimmed().isEmpty();
        }

        // A core with higher rights would read whatever file a foreign profile names.
        void refuseIkev2Files(const QJsonObject &object, const QJsonObject &eap) {
            QStringList named;
            for (const auto &key : {u"certificate_path"_s, u"client_certificate_path"_s, u"client_key_path"_s}) {
                if (ikev2HasText(object, key)) named << key;
                if (ikev2HasText(eap, key)) named << "eap_tls."_L1 + key;
            }
            if (named.isEmpty()) return;
            ParseDiag::Warn(named.join(", "_L1), ValidationText::tr("File paths are not imported; paste the certificate or key into the profile instead."));
        }
    }

    bool ikev2::readSaved(const QJsonObject &object) {
        const auto type = object.value("type"_L1).toString();
        if (type != "ikev2"_L1 && type != "ikev2-client"_L1) return false;
        Server::readSaved(object);
        // Without one it is the usual port of the transport, which need not be the 500 that a new server starts with.
        server_port = object.value("server_port"_L1).toInt();

        ikev2Settings().read(*this, object);
        for (auto *lines : {&client_certificate, &client_key}) *lines = FilledLines(*lines);
        chooseAuth(object);
        const auto eap = object.value("eap_tls"_L1).toObject();
        ikev2EapSettings().read(*this, eap);
        for (auto *lines : {&certificate, &client_certificate, &client_key, &eap_certificate, &ike_proposals, &esp_proposals}) *lines = FilledLines(*lines);
        refuseIkev2Files(object, eap);

        if (object.contains("only_advertised_routes"_L1)) only_advertised_routes = object.value("only_advertised_routes"_L1).toBool();
        if (object.contains("tunnel_dns"_L1)) tunnel_dns = object.value("tunnel_dns"_L1).toString();
        return true;
    }

    // The core's own configuration does not name the way. It follows from what is there.
    void ikev2::chooseAuth(const QJsonObject &object) {
        if (object.contains("auth"_L1)) {
            auth = object.value("auth"_L1).toString();
            return;
        }
        const bool hasCertificate = !client_certificate.isEmpty() || !client_key.isEmpty() ||
                                    ikev2HasText(object, u"client_certificate_path"_s) || ikev2HasText(object, u"client_key_path"_s);
        QStringList given;
        if (!pre_shared_key.isEmpty()) given << kIKEv2AuthPsk;
        if (!username.isEmpty() || !password.isEmpty()) given << kIKEv2AuthEapMschapv2;
        if (hasCertificate) given << kIKEv2AuthCertificate;
        if (object.value("eap_tls"_L1).isObject()) given << kIKEv2AuthEapTls;
        if (given.size() > 1) {
            ParseDiag::Error(u"auth"_s, ValidationText::tr("Set only one way to sign in: a pre-shared key, a username and password, a certificate or EAP-TLS."));
        }
        if (!given.isEmpty()) auth = given.first();
    }

    void ikev2::writeSettings(QJsonObject &into) const {
        ikev2Settings().write(*this, into);
        if (auth != kIKEv2AuthEapTls) return;
        // The core takes this way as soon as the object is there, even an empty one.
        QJsonObject eap;
        ikev2EapSettings().write(*this, eap);
        into.insert("eap_tls"_L1, eap);
    }

    QJsonObject ikev2::saved() const {
        auto object = Wire::Typed(u"ikev2"_s, Server::saved());
        writeSettings(object);
        object.insert("auth"_L1, auth);
        object.insert("only_advertised_routes"_L1, only_advertised_routes);
        object.insert("tunnel_dns"_L1, tunnel_dns);
        return object;
    }

    BuildResult ikev2::build() const {
        Wire::CoreObject core(u"ikev2-client"_s, Server::build());
        auto &object = core.fields();
        if (!name.isEmpty()) object.insert("tag"_L1, name);
        writeSettings(object);
        // The core does not start with settings that the transport has no use for. The check warns about them.
        if (!isOnUdp()) object.remove("nat_traversal_port"_L1);
        if (transport == "tcp"_L1) object.remove("tcp_fallback"_L1);
        if (!object.contains("tcp_fallback"_L1)) object.remove("tcp_fallback_port"_L1);
        return core.result();
    }

    void ikev2::check(Validation::Issues &into) const {
        using Validation::Severity;
        Server::check(into);
        ikev2Settings().check(*this, into);

        const QStringList ways{kIKEv2AuthPsk, kIKEv2AuthEapMschapv2, kIKEv2AuthCertificate, kIKEv2AuthEapTls};
        ReportProblem(into, u"auth"_s, Validation::OneOf(auth, ways, Validation::Empty::Required), auth);
        const bool isEapTls = auth == kIKEv2AuthEapTls;
        if (auth == kIKEv2AuthPsk) {
            if (pre_shared_key.isEmpty()) ReportProblem(into, u"pre_shared_key"_s, ValidationText::tr("Enter the pre-shared key."));
        } else if (auth == kIKEv2AuthEapMschapv2) {
            if (username.isEmpty()) ReportProblem(into, u"username"_s, ValidationText::tr("Enter the username."));
            if (password.isEmpty()) ReportProblem(into, u"password"_s, ValidationText::tr("Enter the password."));
        } else if (isEapTls || auth == kIKEv2AuthCertificate) {
            const auto place = isEapTls ? u"eap_tls."_s : QString();
            if (client_certificate.isEmpty()) ReportProblem(into, place + "client_certificate"_L1, ValidationText::tr("Add the client certificate."));
            if (client_key.isEmpty()) ReportProblem(into, place + "client_key"_L1, ValidationText::tr("Add the client key."));
        }
        ikev2EapSettings().check(*this, into);

        if (nat_traversal_port != 0 && !isOnUdp()) ReportWarning(into, u"nat_traversal_port"_s, ValidationText::tr("Only the UDP transport uses this port, so it is ignored."));
        if (tcp_fallback && transport == "tcp"_L1) ReportWarning(into, u"tcp_fallback"_s, ValidationText::tr("The TCP transport has nothing to fall back from, so this is ignored."));
        if (!tcp_fallback && tcp_fallback_port != 0) ReportWarning(into, u"tcp_fallback_port"_s, ValidationText::tr("Only TCP fallback uses this port, so it is ignored."));

        // One remark of each kind is enough for a list.
        ReportFirst(into, u"ike_proposals"_s, ike_proposals, [](const QString &text) { return Checks::Ikev2Proposal(text, true); });
        ReportFirst(into, u"esp_proposals"_s, esp_proposals, [](const QString &text) { return Checks::Ikev2Proposal(text, false); });
        ReportFirst(into, u"ike_proposals"_s, ike_proposals, Checks::Ikev2WeakAlgorithm, Severity::Warning);
        ReportFirst(into, u"esp_proposals"_s, esp_proposals, Checks::Ikev2WeakAlgorithm, Severity::Warning);
        if (!post_quantum.isEmpty() && !ike_proposals.isEmpty()) {
            ReportProblem(into, u"post_quantum"_s, ValidationText::tr("Post-quantum key exchange brings its own IKE proposals; clear the IKE proposals or turn it off."), post_quantum);
        }
    }

    bool ikev2::isOnUdp() const {
        return transport.isEmpty() || transport == "udp"_L1;
    }

    QString ikev2::shownAddress() const {
        return ::DisplayAddress(server, server_port > 0 ? server_port : isOnUdp() ? 500 : 4500);
    }

    SecurityInfo ikev2::security() const {
        const bool isWeak = std::ranges::any_of(ike_proposals + esp_proposals, [](const QString &text) { return !Checks::Ikev2WeakAlgorithm(text).isEmpty(); });
        if (isWeak) return {.label = QObject::tr("Weak Cipher"), .level = SecurityLevel::Weak};
        return {.label = QObject::tr("IPsec"), .level = SecurityLevel::Secure};
    }

    // Without an ID the core compares the server's certificate with the address that it dials. A shared key has no certificate.
    void ikev2::keepName(const QString &name) {
        if (remote_id.isEmpty() && auth != kIKEv2AuthPsk) remote_id = name;
    }
} // namespace Configs
