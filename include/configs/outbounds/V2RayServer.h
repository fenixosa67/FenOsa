// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs {
    // What VLESS and VMess have in common in sing-box.
    class V2RayServer : public Server {
    public:
        QString uuid;
        // How UDP goes through the connection: "xudp", "packetaddr", or empty for the way of the protocol itself.
        QString packet_encoding = QStringLiteral("xudp");
        // "tcp", "udp" or empty for both.
        QString network;
        TLS tls;
        Transport transport;
        Multiplex multiplex;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;

    protected:
        ServerParts ownParts() override { return {.tls = &tls, .transport = &transport, .multiplex = &multiplex}; }
        // From a link or a configuration of another program.
        void takePacketEncoding(const QString &text);
        [[nodiscard]] QString packetEncodingInLinks() const;
    };
} // namespace Configs
