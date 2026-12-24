// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"
#include "include/configs/parts/VpnSettings.h"

namespace Configs {
    // The ways to sign in to an IKEv2 server. The core takes one of them at a time.
    inline constexpr QLatin1StringView kIKEv2AuthPsk("psk");
    inline constexpr QLatin1StringView kIKEv2AuthEapMschapv2("eap_mschapv2");
    inline constexpr QLatin1StringView kIKEv2AuthCertificate("certificate");
    inline constexpr QLatin1StringView kIKEv2AuthEapTls("eap_tls");
}

namespace Configs {
    class ikev2 : public Server {
    public:
        // Empty is UDP.
        QString transport;
        // One of the above. The core has no such setting: it goes by what it is given.
        QString auth = kIKEv2AuthEapMschapv2;
        QString pre_shared_key;
        QString username;
        QString password;
        // Both for signing in with a certificate and for EAP-TLS.
        QStringList client_certificate;
        QStringList client_key;
        QString eap_identity;
        QString eap_server_name;
        QStringList eap_certificate;
        QString local_id;
        QString remote_id;
        QStringList certificate;

        int nat_traversal_port = 0;
        bool tcp_fallback = false;
        int tcp_fallback_port = 0;
        QStringList ike_proposals;
        QStringList esp_proposals;
        QString post_quantum;
        int mtu = 0;
        QString dpd_interval;
        QString ike_lifetime;
        QString child_lifetime;

        // For the program's routes and DNS, not for the core's endpoint.
        bool only_advertised_routes = true;
        QString tunnel_dns = kTunnelDnsPrefer;

        ikev2() { server_port = 500; }

        bool readSaved(const QJsonObject &object) override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        // Without a port the core takes the usual one of the transport.
        [[nodiscard]] ServerTraits traits() const override { return {.isEndpoint = true, .needsPort = false}; }
        [[nodiscard]] QString portText() const override { return server_port > 0 ? QString::number(server_port) : QString(); }
        [[nodiscard]] QString typeName() const override { return QStringLiteral("IKEv2"); }
        [[nodiscard]] QString shownAddress() const override;
        [[nodiscard]] SecurityInfo security() const override;

    protected:
        void keepName(const QString &name) override;

    private:
        void chooseAuth(const QJsonObject &object);
        void writeSettings(QJsonObject &into) const;
        [[nodiscard]] bool isOnUdp() const;
    };
} // namespace Configs
