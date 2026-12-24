// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/outbounds/VlessEncryption.h"
#include "include/configs/parts/Server.h"

namespace Configs {
    // VLESS as Xray runs it. Its saved form is an outbound of Xray, and with it the settings of the stream and of Mux.
    class xrayVless : public Server {
    public:
        QString uuid;
        QString encryption = QStringLiteral("none");
        QString flow;
        xrayStreamSetting streamSetting;
        xrayMultiplex multiplex;

        bool readLink(const Wire::LinkIn &from) override;
        // False also for a stream that cannot be kept here without losing something.
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        // sing-box only gets a stand-in.
        [[nodiscard]] BuildResult build() const override;
        [[nodiscard]] BuildResult buildXray() const override;
        void check(Validation::Issues &into) const override;
        void dropForeign(Validation::Issues &into) override;
        [[nodiscard]] ServerTraits traits() const override { return {.isOnXray = true}; }
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] SecurityInfo security() const override;

    protected:
        ServerParts ownParts() override { return {.stream = &streamSetting, .xrayMux = &multiplex}; }

    private:
        [[nodiscard]] QString carrier() const;
        [[nodiscard]] QJsonObject settings() const;
        [[nodiscard]] QJsonObject withInterface(QJsonObject stream) const;
        [[nodiscard]] bool isMuxOnByDefault() const;
        [[nodiscard]] QString flowProblem() const;
        void tidyAccount();
        void dropUselessFlow();
    };
} // namespace Configs
