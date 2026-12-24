// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs {
    // JSON that the user wrote for one of the cores: an outbound or a whole configuration.
    class Custom : public Server {
    public:
        // They are saved, so they never change.
        static constexpr auto CustomOutbound = "outbound";
        static constexpr auto CustomFullConfig = "fullconfig";
        static constexpr auto CustomXrayOutbound = "xrayoutbound";
        static constexpr auto CustomXrayFullConfig = "xrayfullconfig";

        // One of the above, and the JSON as it was typed.
        QString type;
        QString config;

        bool readSaved(const QJsonObject &object) override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] QJsonObject identity() const override;
        [[nodiscard]] BuildResult build() const override;
        [[nodiscard]] BuildResult buildXray() const override;
        void check(Validation::Issues &into) const override;
        void dropForeign(Validation::Issues &into) override;
        [[nodiscard]] ServerTraits traits() const override;
        [[nodiscard]] QString typeName() const override;
        // For an outbound where the core connects to, else empty.
        [[nodiscard]] QString address() const override;
        [[nodiscard]] QString shownAddress() const override;
        [[nodiscard]] SecurityInfo security() const override;

    private:
        [[nodiscard]] bool isForXray() const;
        // The outbound that stands for the whole.
        [[nodiscard]] QJsonObject egress() const;
    };

    namespace Checks {
        // Whether the text is JSON with what this kind of it cannot do without.
        QString CustomConfig(const QString &subtype, const QString &text);
    }
} // namespace Configs
