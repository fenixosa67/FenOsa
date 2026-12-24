// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs::Checks {
    // The core takes only the simplest placeholders in it, such as {target}.
    QString MasqueClientPath(const QString &path);
    QString MasqueClientMtu(const QString &mtu);
}

namespace Configs {
    // A MASQUE server that is not Cloudflare's: it knows its users by a name and a password, or by other headers.
    class masqueClient : public Server {
    public:
        QString username, password;
        QString protocol, path;
        // Names and values by turns. The sign-in is not among them.
        QStringList headers;
        // Of HTTP. 0 is the third.
        int version = 0;
        // Never goes over from HTTP/3 to HTTP/2.
        bool disable_version_fallback = false;
        // "extended" or "plain".
        QString http2_connect_mode;
        bool capsule_include_context_id = true;
        // Without any the server gives them.
        QStringList address;
        int mtu = 0;
        TLS tls;
        Quic quic;

        masqueClient() {
            server_port = 443;
            tls.enabled = true;
        }

        [[nodiscard]] bool UsesQuic() const { return version == 0 || version == 3; }

        // As 3x-ui writes it.
        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] QJsonObject identity() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] ServerTraits traits() const override;
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] SecurityInfo security() const override;

    protected:
        ServerParts ownParts() override { return {.tls = &tls, .quic = &quic}; }
        void keepName(const QString &name) override;

    private:
        void readLinkHeaders(const Wire::LinkIn &link);
        void readLinkVersion(const Wire::LinkIn &link);
        void readLinkTls(const Wire::LinkIn &link);
        void dropFiles(const QJsonObject &object);
        void writeExtras(QJsonObject &into) const;
    };
} // namespace Configs

namespace Configs {

    // Whether a masque:// link has the sign-in of such a server. All others are for WARP.
    bool MasqueLinkIsGeneric(const QString &link);
}
