// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <memory>

#include "include/configs/parts/Server.h"
#include "include/configs/parts/VpnSettings.h"

// The parts of an OpenConnect server. Their fields are called what the core calls them.
namespace Configs {
    // A software token: the core works out the codes itself. Without a mode there is none.
    struct OpenConnectToken {
        QString mode;
        QString secret;
        QString secret_path;
        QString pin;
        QString password;
        QString device_id;
        // Of a token that counts its codes.
        qint64 counter = 0;
    };

    // What a phone tells of itself. The core wants all of it or nothing.
    struct OpenConnectMobile {
        QString platform_version;
        QString device_type;
        QString device_unique_id;
    };

    // A program that the core starts while it signs in, to answer the server's questions about the computer.
    struct OpenConnectWrapper {
        QString wrapper_path;
    };

    struct OpenConnectTNCCCertificate {
        QStringList certificate;
        QString certificate_path;
    };

    // The host checker of Juniper: such a program, or the answers themselves.
    struct OpenConnectTNCC {
        QString wrapper_path;
        QString device_id;
        QString user_agent;
        bool machine_identification_enabled = false;
        QList<std::shared_ptr<OpenConnectTNCCCertificate>> certificates;
    };

    // Off without the first of them.
    struct OpenConnectFortinetHostCheck {
        QString hostcheck;
        QString check_virtual_desktop;
    };

    // The answer to one field of a sign-in form. The field is known by its key, or by the form's ID and its name.
    struct OpenConnectFormEntry {
        QString form_id;
        QString submission_key;
        QString name;
        QString value;
        // Asked for before connecting.
        bool promote = false;
    };

    // Not the TLS of the other types. Whatever has a *_path is given either here or as a file.
    struct OpenConnectTLS {
        bool insecure = false;
        QString server_name;
        QStringList peer_fingerprint;
        bool system_trust_disabled = false;
        QStringList certificate_authority;
        QString certificate_authority_path;
        QStringList client_certificate;
        QString client_certificate_path;
        QStringList client_key;
        QString client_key_path;
        QString client_key_password;
        // The second certificate of a server that asks for two.
        QStringList mca_certificate;
        QString mca_certificate_path;
        QStringList mca_key;
        QString mca_key_path;
        QString mca_key_password;
    };

    class openconnect : public Server {
    public:
        // The maker of the server. Empty is AnyConnect.
        QString flavor;
        QString server_path;
        QString username;
        QString password;
        QString auth_group;
        QString cookie;
        std::shared_ptr<OpenConnectTLS> tls = std::make_shared<OpenConnectTLS>();
        std::shared_ptr<OpenConnectToken> token = std::make_shared<OpenConnectToken>();
        QList<std::shared_ptr<OpenConnectFormEntry>> form_entries;

        // What the server is told about this computer.
        QString reported_os;
        QString user_agent;
        QString version;
        QString local_hostname;
        std::shared_ptr<OpenConnectMobile> mobile = std::make_shared<OpenConnectMobile>();
        std::shared_ptr<OpenConnectWrapper> csd = std::make_shared<OpenConnectWrapper>();
        std::shared_ptr<OpenConnectWrapper> hip = std::make_shared<OpenConnectWrapper>();
        std::shared_ptr<OpenConnectTNCC> tncc = std::make_shared<OpenConnectTNCC>();
        std::shared_ptr<OpenConnectFortinetHostCheck> fortinet_host_check = std::make_shared<OpenConnectFortinetHostCheck>();

        bool no_udp = false;
        int dtls_local_port = 0;
        bool compression_disabled = false;
        QString compression_mode;
        bool ipv6_disabled = false;
        bool http_keepalive_disabled = false;
        bool xml_post_disabled = false;
        bool external_auth_disabled = false;
        bool password_authentication_disabled = false;
        bool tcp_keep_alive_enabled = false;
        bool pfs = false;
        bool allow_insecure_crypto = false;
        int mtu = 0;
        int base_mtu = 0;
        QString dpd_interval;
        QString reconnect_timeout;
        QString trojan_interval;
        int queue_length = 0;

        bool system = false;
        // Of the network adapter. The core calls it "name".
        QString interface_name;
        QString udp_timeout;
        QString udp_mapping;
        QString udp_filtering;
        int udp_nat_max = 0;

        // For the program itself, the core does not get them.
        int otp_profile_id = -1;
        bool only_advertised_routes = true;
        QString tunnel_dns = kTunnelDnsPrefer;

        // Takes the address apart; without a scheme it is HTTPS. An address that cannot be read changes nothing.
        void SetServerUrl(const QString &url);

        bool readSaved(const QJsonObject &object) override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        void dropForeign(Validation::Issues &issues) override;
        // Without a port it is the one of HTTPS.
        [[nodiscard]] ServerTraits traits() const override { return {.isEndpoint = true, .needsPort = false}; }
        [[nodiscard]] QString typeName() const override { return QStringLiteral("OpenConnect"); }
        // The core takes address, port and path as one, and so they are shown.
        [[nodiscard]] QString shownAddress() const override;
        [[nodiscard]] SecurityInfo security() const override;

    protected:
        void keepName(const QString &name) override;

    private:
        void writeSettings(QJsonObject &into) const;
        void checkConnection(Validation::Issues &into) const;
        void checkFiles(Validation::Issues &into) const;
        void checkSignIn(Validation::Issues &into) const;
        [[nodiscard]] QString reportedOsProblem() const;
    };
} // namespace Configs
