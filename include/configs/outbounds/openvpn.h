// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <memory>

#include "include/configs/outbounds/OpenVpnSyntax.h"
#include "include/configs/parts/Server.h"
#include "include/configs/parts/VpnSettings.h"

// The parts of an OpenVPN server. Their fields are called what the core calls them.
namespace Configs {
    // The transports of a connection. With a number it is one kind of address only.
    inline const QStringList openvpnNetworks{QString(), "udp", "udp4", "udp6", "tcp", "tcp4", "tcp6"};

    // One of several servers that are tried in turn.
    struct OpenVPNRemote {
        QString server;
        int server_port = 0;
        QString network;
    };

    // What becomes of the options from the server that start with this text.
    struct OpenVPNPullFilter {
        QString action;
        QString text;
    };

    // The key around the control channel: tls_auth, tls_crypt or tls_crypt_v2. Without a type there is none.
    struct OpenVPNControlWrap {
        QString type;
        QStringList key;
        QString key_path;
        QString direction;
    };

    // Not the TLS of the other types. Whatever has a *_path is given either here or as a file.
    struct OpenVPNTLS {
        // What the server is known by.
        QStringList certificate;
        QString certificate_path;
        QStringList peer_fingerprint;
        QString crl_path;
        QString server_name;
        QString server_name_type;
        QStringList remote_certificate_ku;
        QString remote_certificate_eku;
        QString remote_certificate_tls;
        QString ns_certificate_type;
        QString certificate_profile;

        // What the server knows this client by.
        QStringList client_certificate;
        QString client_certificate_path;
        QStringList client_key;
        QString client_key_path;

        QString version_min;
        QString version_max;
        QString cipher;
        QString groups;
        std::shared_ptr<OpenVPNControlWrap> control_wrap = std::make_shared<OpenVPNControlWrap>();
    };

    class openvpn : public Server {
    public:
        // "static_key" for a key that both sides share. Everything else is TLS.
        QString mode;
        QString network;
        // They take the place of the server's own address and port.
        QList<std::shared_ptr<OpenVPNRemote>> servers;
        bool remote_random = false;

        QString username;
        QString password;
        QString auth_retry;
        // The question that is asked besides the password, and whether the answer is shown.
        QString static_challenge;
        bool static_challenge_echo = false;
        std::shared_ptr<OpenVPNTLS> tls = std::make_shared<OpenVPNTLS>();

        // For the mode with a static key.
        QStringList static_key;
        QString static_key_path;
        QString key_direction;
        QString cipher;

        QStringList data_ciphers;
        QString data_ciphers_fallback;
        QString auth;

        // The addresses inside the tunnel, unless the server gives them.
        QStringList address;
        QString peer_address;
        QString peer_address_ipv6;
        QString topology;
        bool route_no_pull = false;
        QList<std::shared_ptr<OpenVPNPullFilter>> pull_filters;
        QStringList routes;
        QString route_gateway;
        int route_metric = 0;
        bool redirect_gateway = false;
        QStringList redirect_gateway_flags;
        bool redirect_private = false;
        bool block_ipv6 = false;

        int mtu = 0;
        int mss_fix = 0;
        bool mss_fix_disabled = false;
        QString mss_fix_mode;
        int fragment = 0;
        int replay_window = 0;
        QString replay_window_time;
        QString compression;
        QString compression_lzo;
        QString allow_compression;

        QString ping_interval;
        QString ping_restart;
        bool ping_restart_disabled = false;
        QString renegotiate_interval;
        bool renegotiate_disabled = false;
        qint64 renegotiate_bytes = 0;
        qint64 renegotiate_packets = 0;
        QString tls_timeout;
        QString handshake_window;
        int explicit_exit_notify = 0;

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

        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        void dropForeign(Validation::Issues &issues) override;
        // To one address, so the list of servers goes; what its first entry says of the port and the transport stays.
        void moveTo(const QString &address, int port) override;
        [[nodiscard]] ServerTraits traits() const override {
            return {.isEndpoint = true, .needsAddress = servers.isEmpty(), .needsPort = servers.isEmpty()};
        }
        [[nodiscard]] QString typeName() const override { return QStringLiteral("OpenVPN"); }
        [[nodiscard]] SecurityInfo security() const override;

    private:
        [[nodiscard]] bool isStaticKeyMode() const { return mode == QLatin1String("static_key"); }
        // Whether there is anything to tell the right server by.
        [[nodiscard]] bool knowsServer() const;
        void writeSettings(QJsonObject &into) const;
        void putLogin(QJsonObject &into) const;
        void checkLists(Validation::Issues &into) const;
        void checkMode(Validation::Issues &into) const;
        void checkStaticKey(Validation::Issues &into) const;
        void checkTls(Validation::Issues &into) const;
        void checkSwitches(Validation::Issues &into) const;
    };
} // namespace Configs
