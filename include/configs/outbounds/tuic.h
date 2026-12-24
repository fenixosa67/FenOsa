// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Server.h"

namespace Configs {
    // How fast a QUIC connection may send. Hysteria and others know the same ways.
    inline const QStringList ccAlgorithms{"cubic", "new_reno", "bbr"};
}

namespace Configs {
    class tuic : public Server {
    public:
        QString uuid, password;
        QString congestion_control;
        // "native", "quic" or empty. Without a meaning when UDP goes over a stream.
        QString udp_relay_mode;
        bool udp_over_stream = false;
        bool zero_rtt_handshake = false;
        QString heartbeat;
        TLS tls;
        Quic quic;

        tuic() { tls.utls.supported = false; }

        bool readLink(const Wire::LinkIn &from) override;
        bool readSaved(const QJsonObject &object) override;
        bool readClash(const clash::Entry &entry) override;
        [[nodiscard]] QString link() const override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] ServerTraits traits() const override { return {.isAlwaysTls = true, .dialsTcp = false}; }
        [[nodiscard]] QString typeName() const override;
        [[nodiscard]] SecurityInfo security() const override;

    protected:
        ServerParts ownParts() override { return {.tls = &tls, .quic = &quic}; }
    };
} // namespace Configs
