// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs::Checks {
    // SOCKS4 has no password at all, SOCKS5 sends it only along with a user name.
    QString SocksAuth(int version, const QString &username, const QString &password);
}

namespace Configs {
    class socks : public Server {
    public:
        QString username, password;
        // 4 or 5.
        int version = 5;
        // Lets a server of version 4 look names up itself.
        bool socks4a = false;
        // UDP over TCP and its version: 1, 2 or 0 for what the core prefers.
        bool uot = false;
        int uot_version = 0;
        // "tcp", "udp" or empty for both.
        QString network;
        // The server is whatever is the gateway of the network at the moment. The address is not used.
        bool use_gateway = false;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] QJsonObject identity() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] ServerTraits traits() const override { return {.needsAddress = !use_gateway}; }
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] QString shownAddress() const override;
        [[nodiscard]] SecurityInfo security() const override;
    };
} // namespace Configs
