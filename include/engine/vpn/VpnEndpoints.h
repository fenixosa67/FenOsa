// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QMap>
#include <QString>
#include <QStringList>

#include <memory>

namespace libcore {
    struct VPNEndpointStatus;
}

namespace Configs {
    class Profile;
}

// The OpenVPN, OpenConnect and IKEv2 endpoints of the running profile, as they are shown.
namespace Stats {
    struct VpnEndpointView {
        QString tag;
        QString displayName;
        QString state;
        QString error;
        QString server;
        QString network;
        QString cipher;
        QStringList ipv4;
        QStringList ipv6;
        QStringList dns;
        QStringList routes;
        QStringList excludedRoutes;
        QStringList domains;
        int mtu = 0;
        qint64 connectedSince = 0;
        bool connected = false;
    };

    // The core knows the endpoints only by the tags in its configuration. Whoever starts one says whose they are. Any thread.
    void SetVpnEndpointProfiles(const QMap<QString, int> &tagToProfileID);
    int VpnEndpointProfileID(const QString &tag); // below 0: of none
    QString VpnEndpointDisplayName(const QString &tag);

    // The profile itself, or the last one of its chain, if that is such an endpoint; else nullptr.
    std::shared_ptr<Configs::Profile> VpnExitEndpoint(const std::shared_ptr<Configs::Profile> &ent);

    QString VpnStateText(const QString &state);
    // For the status of the whole connection.
    QString VpnExitStateText(const QString &state, const QString &error);
}
