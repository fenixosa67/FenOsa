// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs::Checks {
    // Names and values by turns.
    QString HeaderNames(const QStringList &headers);
}

namespace Configs {
    // A proxy that is asked with CONNECT by the network code of Chromium.
    class naive : public Server {
    public:
        QString username, password;
        // Only with QUIC: "bbr", "bbr2", "cubic" or "reno".
        QString congestion_control;
        // Names and values by turns.
        QStringList extra_headers;
        // More connections than a browser would open. 0: as a browser does.
        int insecure_concurrency = 0;
        // HTTP/3 instead of HTTP/2.
        bool quic = false;
        // UDP goes over TCP.
        bool uot = false;
        TLS tls;

        naive() {
            tls.enabled = true;
            tls.utls.supported = false;
        }

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] ServerTraits traits() const override { return {.isAlwaysTls = true, .isLimitedTls = true, .dialsTcp = !quic}; }
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] SecurityInfo security() const override;

    protected:
        ServerParts ownParts() override { return {.tls = &tls}; }
    };
} // namespace Configs
