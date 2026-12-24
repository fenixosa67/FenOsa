// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs {
    // Past every server, by a network interface or an address of this computer.
    class direct : public Server {
    public:
        bool readSaved(const QJsonObject &object) override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] QString shownAddress() const override;
        // It is no tunnel, so there is nothing to say about its protection.
        [[nodiscard]] SecurityInfo security() const override { return {}; }
        [[nodiscard]] ServerTraits traits() const override { return {.hasAddress = false}; }
    };
} // namespace Configs
