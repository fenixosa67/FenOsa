// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Part.h"

namespace Configs {
    // Congestion control that keeps to fixed speeds in Mbps.
    struct TcpBrutal {
        bool enabled = false;
        int up_mbps = 0;
        int down_mbps = 0;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
    };

    // Many streams over few connections. Without settings of its own a server takes those of the program.
    class Multiplex {
    public:
        Choice enabled;
        QString protocol;
        // The core uses either the first two or the last one.
        int max_connections = 0;
        int min_streams = 0;
        int max_streams = 0;
        bool padding = false;
        TcpBrutal brutal;

        void readLink(const Wire::LinkIn &link);
        void readSaved(const QJsonObject &object);
        void readClash(const clash::Entry &entry);
        void writeLink(QUrlQuery &into) const;
        [[nodiscard]] QJsonObject saved() const;
        [[nodiscard]] BuildResult build() const;
        void check(Validation::Issues &into) const;

    private:
        // Its own settings count only while it is switched on by itself.
        [[nodiscard]] bool isCustom() const;
    };
}
