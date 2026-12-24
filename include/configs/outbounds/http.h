// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs::Checks {
    // The core sends the password only along with a user name.
    QString HttpAuth(const QString &username, const QString &password);
    QString HttpVersion(int version, bool isWithoutFallback, bool isTls, bool hasPathOrHost);
    QString Http3Utls(bool isUtls);
}

namespace Configs {
    // A proxy that is asked with CONNECT.
    class http : public Server {
    public:
        QString username, password;
        QString path;
        // Names and values by turns.
        QStringList headers;
        // 0: the best that the server and the other settings allow, up to HTTP/2.
        int version = 0;
        bool disable_version_fallback = false;
        TLS tls;

        [[nodiscard]] bool HasHostHeader() const;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        // HTTP/3 falls back to TCP unless it must not.
        [[nodiscard]] ServerTraits traits() const override { return {.dialsTcp = version != 3 || !disable_version_fallback}; }
        [[nodiscard]] QString typeName() const override;

    protected:
        ServerParts ownParts() override { return {.tls = &tls}; }
    };
} // namespace Configs
