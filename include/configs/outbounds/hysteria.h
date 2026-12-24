// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>

#include "include/configs/parts/Server.h"

namespace Configs {
    // Two protocols that share little more than the name: "1" and "2".
    class hysteria : public Server {
    public:
        QString protocol_version = QStringLiteral("1");
        // The client hops between them, so they take the place of the one port: "2000:3000".
        QStringList server_ports;
        QString hop_interval;
        int up_mbps = 0, down_mbps = 0;
        // The password of the disguise.
        QString obfs;

        // Of the first version. The type is "BASE64" or "STRING".
        QString auth_type, auth;

        // The rest is of the second.
        QString password;
        // Empty for none, which keeps the password for later. The sizes belong to "gecko".
        QString obfs_type = QStringLiteral("salamander");
        int min_packet_size = 0, max_packet_size = 0;
        // With it every hop takes a random time between the two.
        QString hop_interval_max;
        QString bbr_profile;
        // Otherwise the handshake looks like Chrome's.
        bool disable_chrome_parrot = false;

        // A server behind NAT has no address: both sides meet at a third one.
        bool realm_enabled = false;
        QString realm_server_url, realm_token, realm_id;
        QStringList realm_stun_servers;
        // 4, 6 or 0 for both.
        int realm_ip_version = 0;
        bool realm_port_mapping = false;
        QString realm_port_mapping_timeout, realm_port_mapping_lifetime;
        // Only comes with an import.
        QJsonObject realm_http_client;

        TLS tls;
        Quic quic;

        hysteria() { tls.utls.supported = false; }

        [[nodiscard]] bool RealmActive() const { return realm_enabled && protocol_version == QLatin1StringView("2"); }
        [[nodiscard]] bool isDisguised() const { return !obfs.isEmpty() && !obfs_type.trimmed().isEmpty(); }

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] QJsonObject identity() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        void moveTo(const QString &address, int port) override;
        [[nodiscard]] ServerTraits traits() const override;
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] QString shownAddress() const override;
        [[nodiscard]] SecurityInfo security() const override;

    protected:
        ServerParts ownParts() override { return {.tls = &tls, .quic = &quic}; }

    private:
        [[nodiscard]] bool isFirst() const { return protocol_version == QLatin1StringView("1"); }
        [[nodiscard]] bool isHopping() const { return !RealmActive() && !server_ports.isEmpty(); }

        void readFirstLink(const Wire::LinkIn &from);
        void readSecondLink(const Wire::LinkIn &from);
        void readRealmLink(const Wire::LinkIn &from, bool isPlainHttp);
        void readFirstSaved(const QJsonObject &object);
        void readSecondSaved(const QJsonObject &object);
        void readFirstClash(const clash::Entry &entry);
        void readSecondClash(const clash::Entry &entry);
        void readClashHops(const QString &given);

        // Import drops what cannot work. The hop times are looked at as they were given.
        void dropBadPacketSizes();
        void dropBadHops(const QString &interval, const QString &longest, const QString &field);

        void writeAuth(QJsonObject &into) const;
        void writeRealm(QJsonObject &into) const;

        void checkPorts(Validation::Issues &into) const;
        void checkHops(Validation::Issues &into) const;
        void checkDisguise(Validation::Issues &into) const;
        [[nodiscard]] QString realmProblem() const;
    };
} // namespace Configs
