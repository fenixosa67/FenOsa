// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <memory>

class QWidget;

// Cloudflare WARP. The core talks to Cloudflare; this asks the core.
namespace Warp {
    // A device that is registered there, with all that a tunnel needs.
    struct Identity {
        QString deviceId;
        QString token;
        QString privateKey;
        QString peerPublicKey;
        QString endpoint;
        QString ipv4;
        QString ipv6;
        QList<int> reserved;
    };

    // Registers a new device for a tunnel of this type, "wireguard" or "masque". Null on an error. Blocks: never on the main thread.
    std::shared_ptr<Identity> Register(const QString &tunnelType, QString *error);

    // Packets that make the start of an AmneziaWG tunnel look like QUIC, made by the core without the network. Empty on an error.
    // Blocks: never on the main thread.
    QStringList MakeCamouflage(QString &error);
}
