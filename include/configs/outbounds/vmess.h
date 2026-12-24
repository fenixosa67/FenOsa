// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/outbounds/V2RayServer.h"

namespace Configs {
    class vmess : public V2RayServer {
    public:
        // Saved as "security".
        QString cipher = QStringLiteral("auto");
        // Above zero for the first version of the protocol.
        int alter_id = 0;
        bool global_padding = false;
        bool authenticated_length = false;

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
        void dropUnknownCipher();
        // The JSON that v2rayN packs into its links.
        bool readV2RayN(const QJsonObject &object);
        bool readV2RayNTls(const QJsonObject &object);
        void readV2RayNTransport(const QJsonObject &object, bool isRawHttp);
        // What that JSON has no place for stands in a field of our own, written as in a link.
        void readV2RayNExtra(const QString &query);
        [[nodiscard]] QUrlQuery v2rayNExtra() const;
    };
} // namespace Configs
