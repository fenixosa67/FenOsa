// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs {
    class snell : public Server {
    public:
        // 4, 5 or 6. The core has a client for 4 and one for 6; servers of version 5 answer that of 4.
        int version = 4;
        QString psk;
        // Tells the users of one server apart.
        QString userkey;
        bool reuse = false;
        // "tcp", "udp" or empty for both.
        QString network;
        // Up to version 5: "http" or "tls", and the name that the disguise asks for.
        QString obfs_mode, obfs_host;
        // Only in version 6: "default", "unshaped" or "unsafe-raw", as the server has it.
        QString mode;

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] SecurityInfo security() const override;

    private:
        [[nodiscard]] bool hasModes() const { return version == 6; }
    };
} // namespace Configs
