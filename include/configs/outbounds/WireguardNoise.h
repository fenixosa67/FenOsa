// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QStringList>

// Other programs hide the start of a WireGuard connection behind noise of their own. Its closest likeness here is the junk of AmneziaWG.
namespace Configs {
    class AmneziaWg;

    // Of an Xray fork: before each handshake `count` datagrams of `size` bytes.
    struct XrayNoise {
        QString kind;
        QString count;
        QString size;

        // Unless the profile has junk settings of its own. True when the connection has to begin like QUIC.
        bool applyTo(AmneziaWg &server, bool hasJunk) const;
    };

    // Of Hiddify: junk, and packets made after patterns.
    struct HiddifyNoise {
        QString mode;
        QString count;
        QString size;
        QStringList packets;
        // What remarks call two of them.
        QString modeField;
        QString packetsField;

        void applyTo(AmneziaWg &server) const;
    };
} // namespace Configs
