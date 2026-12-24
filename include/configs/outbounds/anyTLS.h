// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs {
    namespace Checks {
        // The client tells the server about itself in lines of key=value.
        QString AnyTlsClientMetadata(const QString &text);
    }

    class anyTLS : public Server {
    public:
        QString password;
        QString idle_session_check_interval = QStringLiteral("30s");
        QString idle_session_timeout = QStringLiteral("30s");
        // Sessions that are kept open without a use.
        int min_idle_session = 5;
        QString client_metadata;
        TLS tls;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] ServerTraits traits() const override { return {.isAlwaysTls = true}; }

    protected:
        ServerParts ownParts() override { return {.tls = &tls}; }
    };
} // namespace Configs
