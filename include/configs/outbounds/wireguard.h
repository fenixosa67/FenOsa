// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/outbounds/AmneziaWg.h"
#include "include/configs/parts/Server.h"

namespace Configs {
    // The other end of the tunnel. Its address and port are those of the server.
    struct WireguardPeer {
        QString public_key;
        QString pre_shared_key;
        // Three bytes in the header of every packet, by which Cloudflare tells its clients apart.
        QList<int> reserved;
        // Seconds, or a range such as 22-30 with AmneziaWG 3.0.
        QString persistent_keepalive;
    };

    class wireguard : public Server, public AmneziaWg {
    public:
        QString private_key;
        WireguardPeer peer;
        // Of this side in the tunnel.
        QStringList address;
        int mtu = 1420;
        // A network interface of the system instead of one inside the core.
        bool system = false;
        int worker_count = 0;
        QString udp_timeout;

        // A file of wg-quick, with an [Interface] and one or more [Peer] sections.
        bool readFile(const QString &text);
        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] ServerTraits traits() const override { return {.isEndpoint = true}; }
        [[nodiscard]] QString typeName() const override { return QStringLiteral("WireGuard"); }
        [[nodiscard]] SecurityInfo security() const override;

    private:
        // Puts the settings of the peer, the address included, where a profile and the core have them.
        void writePeer(QJsonObject &into, bool isForCore) const;
        // The core wants a prefix with every address. Import leaves out what is no address.
        void tidyAddresses();
        [[nodiscard]] bool isComplete() const { return !private_key.isEmpty() && !peer.public_key.isEmpty() && !server.isEmpty(); }
    };

    // What the readers of links, files and other programs' profiles share.
    namespace Wireguard {
        const Wire::Table<wireguard> &Settings();
        const Wire::Table<WireguardPeer> &PeerSettings();

        // Three numbers with commas, dashes or the like between them, or the same bytes in Base64. Says so when it is neither.
        QList<int> ReadReserved(const QString &text, const QString &shown);
        QStringList SplitAddresses(const QString &text);
        // This program sends everything through the tunnel, so it says so when a profile wanted something else.
        void WarnOfSplitTunnel(const QString &field, const QStringList &allowed);
    }
} // namespace Configs
