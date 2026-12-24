// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs {
    class Trojan : public Server {
    public:
        QString password;
        // "tcp", "udp" or empty for both.
        QString network;
        TLS tls;
        Transport transport;
        Multiplex multiplex;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] QString typeName() const override;

    protected:
        ServerParts ownParts() override { return {.tls = &tls, .transport = &transport, .multiplex = &multiplex}; }
    };
} // namespace Configs
