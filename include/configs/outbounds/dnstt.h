// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/outbounds/DnsTunnelServer.h"

namespace Configs {
    // DNSTT and VayDNS, which grew out of it.
    class dnstt : public DnsTunnelServer {
    public:
        // "dnstt" or "vaydns".
        QString mode = QStringLiteral("dnstt");
        // VayDNS that talks as DNSTT does, for a server of the latter.
        bool dnstt_compat = false;
        QString domain;
        QString public_key;
        // Empty and 0 leave these to the core.
        QString record_type;
        int client_id_size = 0;
        int max_qname_len = 0;
        double rps = 0;
        QString idle_timeout, keepalive_interval, handshake_timeout;
        QString resolver_strategy;
        // For every resolver that is asked over UDP.
        bool tcp_fallback = false;

        // What the server's end of the tunnel leads to: "socks", "shadowsocks" or "ssh". Empty: the next server of a chain.
        QString backend;
        QString socks_username, socks_password;
        bool socks_udp_over_tcp = false;
        QString ss_method, ss_password;
        bool ss_udp_over_tcp = false;
        QString ssh_user, ssh_password;
        QString ssh_private_key, ssh_private_key_path, ssh_private_key_passphrase;
        QStringList ssh_host_key, ssh_host_key_algorithms;
        QString ssh_client_version;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] QJsonObject identity() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] QString shownAddress() const override { return domain; }
        [[nodiscard]] SecurityInfo security() const override;

    private:
        bool readDnst(const QString &link);
        bool readBackend(const DnstLink &link);
        void readVayDns(const QHash<QString, QString> &given);
        // The links of SlipNet are read in a file of their own.
        bool readSlipNet(const QString &link);

        [[nodiscard]] bool isVayDns() const { return mode == QLatin1StringView("vaydns"); }
        [[nodiscard]] bool isClassic() const { return !isVayDns() || dnstt_compat; }
        // The settings that profiles and the core have in the same form.
        [[nodiscard]] QJsonObject settings(bool isForCore) const;
        void checkTunnel(Validation::Issues &into) const;
        void checkBackend(Validation::Issues &into) const;
    };
} // namespace Configs

namespace Configs::Checks {
    // `isClassic`: the tunnel talks as DNSTT does.
    QString DnsttRecordType(const QString &type, bool isClassic);
    // Queries in a second.
    QString DnsttRate(double rate);
}
