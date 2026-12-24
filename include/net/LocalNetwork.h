// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QHostAddress>
#include <QList>
#include <QNetworkInterface>
#include <QString>

// This computer's own addresses, and the address of the program's inbound.
namespace LocalNetwork {
    // Whether other computers can reach the inbound. It takes no wildcard for that: any address but a loopback one lets them in.
    bool LanInboundEnabled();
    // Where programs of this computer find the inbound; an IPv6 address comes without brackets.
    QString InboundConnectHost();

    // Where other computers find this one, in brackets when it is IPv6. Empty: nowhere. Never an address of a tunnel.
    QString LanAddress();
    // Whether the text is an address of this computer, those of tunnels included.
    bool IsOwnAddress(const QString &host);

    // LanAddress() without the computer around it.
    struct Adapter {
        QString name;  // of the device
        QString label; // for people
        QNetworkInterface::InterfaceType type = QNetworkInterface::Unknown;
        QNetworkInterface::InterfaceFlags flags;
        int index = 0;
        QList<QHostAddress> addresses;
    };

    // Without the name of the adapter that IPv6 addresses of the local network carry.
    QString PlainAddress(QHostAddress address);

    // `outgoing` is the address that connections to the internet leave from now, `last` the one they left from before the
    // tunnel took them over; it is updated.
    QString PickLanAddress(const QList<Adapter> &adapters, const QString &outgoing, QString &last);
}
