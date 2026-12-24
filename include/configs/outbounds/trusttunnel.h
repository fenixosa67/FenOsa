// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs {
    class trusttunnel : public Server {
    public:
        QString username, password;
        bool health_check = false;
        // HTTP/3 instead of HTTP/2. The congestion control is only for it.
        bool quic = false;
        QString congestion_control;
        // The name that is sent, when the certificate is for another one.
        QString custom_sni;
        // Servers let in whom they know by the random bytes of the greeting: "prefix/mask", or a key to make them from.
        QString client_random, client_random_auth_key;
        TLS tls;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] ServerTraits traits() const override { return {.isAlwaysTls = true, .dialsTcp = !quic}; }
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] SecurityInfo security() const override;

        // The names that the official client has for what its greeting looks like.
        static bool KnowsTlsProfile(const QString &profile);
        // Takes the greeting that comes closest. False: there is no such profile.
        bool applyTlsProfile(const QString &profile);

        // The address of the subscription in an official link, with all its secrets. Empty when there is none.
        static QString DeepLinkSubscription(const QString &link);

    protected:
        ServerParts ownParts() override { return {.tls = &tls}; }

    private:
        bool readDeepLink(const QString &payload);
        bool readDeepLinkProfile(const QByteArray &value);
        [[nodiscard]] BuildResult builtTls() const;
    };
} // namespace Configs
