// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Part.h"

namespace Configs {
    namespace Checks {
        // An address with a zone ("fe80::1%eth0") is fine as well.
        QString BindAddress6(const QString &text);
    }

    // How the core opens the connection to a server.
    class Dial {
    public:
        bool reuse_addr = false;
        QString connect_timeout;
        bool tcp_fast_open = false;
        bool tcp_multi_path = false;
        bool udp_fragment = false;
        bool quic_opener = false;
        QString bind_interface;
        QString inet4_bind_address;
        QString inet6_bind_address;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
        [[nodiscard]] BuildResult build() const;
        void check(Validation::Issues &into) const;
    };
} // namespace Configs
