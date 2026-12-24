// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Part.h"

namespace Configs {
    namespace Checks {
        // Any other size the core changes without a word.
        QString QuicInitialPacketSize(const QString &text);
    }

    // The settings of QUIC, which stand beside those of the server. What is empty or 0 is taken from the program's settings.
    class Quic {
    public:
        QString idle_timeout;
        QString keep_alive_period;
        QString stream_receive_window;
        QString connection_receive_window;
        int max_concurrent_streams = 0;
        int initial_packet_size = 0;
        Choice disable_path_mtu_discovery;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
        [[nodiscard]] BuildResult build() const;
        void check(Validation::Issues &into) const;
    };
} // namespace Configs
