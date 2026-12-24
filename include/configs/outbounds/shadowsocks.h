// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs::Checks {
    QString ShadowsocksMethod(const QString &method);
    // The methods of 2022 take keys in base64, with ':' between them, all others any password.
    QString ShadowsocksPassword(const QString &method, const QString &password);
}

namespace Configs {
    // As the last hop behind ShadowTLS it is never dialed itself and needs no address.
    class shadowsocks : public Server {
    public:
        QString method, password;
        QString plugin, plugin_opts;
        // UDP goes over TCP. Version 0 is the core's usual one, which is 2.
        bool uot = false;
        int uot_version = 0;
        // Only "tcp" or "udp". Empty: both.
        QString network;
        Multiplex multiplex;

        bool readLink(const Wire::LinkIn &given) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        // The JSON of subscriptions that SIP008 describes.
        bool readSip008(const QJsonObject &entry);
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] ServerTraits traits() const override { return {.needsAddress = false, .needsPort = false}; }
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] SecurityInfo security() const override;

    protected:
        ServerParts ownParts() override { return {.multiplex = &multiplex}; }

    private:
        void readSettings(const QJsonObject &object, const QString &uotKey);
        bool readLogin(const Wire::LinkIn &link);
    };
} // namespace Configs
