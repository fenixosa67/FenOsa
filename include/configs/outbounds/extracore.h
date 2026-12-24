// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs {
    // Another program that FenOsa starts beside its core and reaches through the SOCKS5 port it opens.
    class extracore : public Server {
    public:
        QString socksAddress = QStringLiteral("127.0.0.1");
        int socksPort = 1080;
        QString extraCorePath;
        // As on a command line. "%s" stands for the file that the configuration is written to.
        QString extraCoreArgs;
        QString extraCoreConf;
        bool noLogs = false;

        bool readSaved(const QJsonObject &object) override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] ServerTraits traits() const override { return {.isProgram = true, .hasAddress = false}; }
        [[nodiscard]] QString typeName() const override;
        // Nobody knows what the other program does.
        [[nodiscard]] SecurityInfo security() const override { return {}; }
    };
} // namespace Configs
