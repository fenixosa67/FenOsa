// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs {
    // Servers that are passed one after the other. What it is made of is known only where the configuration is put together.
    class chain : public Server {
    public:
        // Profiles, the first one is where the traffic goes in.
        QList<int> list;

        bool readSaved(const QJsonObject &object) override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] QString shownAddress() const override { return {}; }
        // As good as its links.
        [[nodiscard]] SecurityInfo security() const override { return {}; }
        [[nodiscard]] ServerTraits traits() const override { return {.hasAddress = false}; }
    };
} // namespace Configs
