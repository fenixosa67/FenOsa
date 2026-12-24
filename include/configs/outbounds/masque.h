// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs {
    class WarpParameters;

    // Cloudflare's WARP over HTTP. Any other MASQUE server is a masqueClient.
    class masque : public Server {
    public:
        // The device's own key, and the one that the server has to have.
        QString private_key, peer_public_key;
        QStringList address;
        int mtu = 1280;
        // Of HTTP: 2 or 3. 0 begins with the third as well.
        int http_version = 0;
        // Never goes over from HTTP/3 to HTTP/2.
        bool disable_version_fallback = false;
        TLS tls;
        Quic quic;

        masque();

        // As v2rayNG, MahsaNG and Hiddify write it.
        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] QJsonObject identity() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] ServerTraits traits() const override;
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] SecurityInfo security() const override;

    protected:
        ServerParts ownParts() override { return {.tls = &tls, .quic = &quic}; }

    private:
        bool readLinkKeys(const Wire::LinkIn &link, const WarpParameters &parameters, const QString &login);
        void readLinkEndpoint(const WarpParameters &parameters);
        void readLinkTunnel(const WarpParameters &parameters);
        void readLinkTls(const Wire::LinkIn &link, const WarpParameters &parameters);
        // The one version of HTTP that other programs use when it was chosen.
        void useOnlyHttp(int version);
        void readClashProxyMode(const clash::Entry &entry);
    };
} // namespace Configs
