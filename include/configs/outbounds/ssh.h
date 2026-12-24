// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/outbounds/SshKeys.h"
#include "include/configs/parts/Server.h"

namespace Configs {
    class ssh : public Server {
    public:
        QString user, password;
        // The key itself, or the file it is in.
        QString private_key, private_key_path;
        QString private_key_passphrase;
        // The keys the server may have. Without them any server is believed.
        QStringList host_key;
        QStringList host_key_algorithms;
        QString client_version;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] ServerTraits traits() const override { return {.needsPort = false}; }
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] SecurityInfo security() const override;
    };
} // namespace Configs
