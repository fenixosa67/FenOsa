// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs {
    class shadowtls : public Server {
    public:
        // 1 to 3. The core takes 0 for 1.
        int version = 1;
        // Since version 2 the server has one.
        QString password;
        TLS tls;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] QJsonObject identity() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] ServerTraits traits() const override { return {.isAlwaysTls = true}; }

    protected:
        ServerParts ownParts() override { return {.tls = &tls}; }

    private:
        void writeVersion(QJsonObject &into) const;
    };
} // namespace Configs
