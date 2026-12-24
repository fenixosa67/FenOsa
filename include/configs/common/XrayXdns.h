// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

#include "include/validation/Validation.h"

// XDNS of Xray: mKCP whose packets travel as questions to a DNS server, by the mask "xdns" in the finalmask.
namespace Configs {
    class Profile;

    bool XrayFinalmaskHasXdns(const QJsonObject &finalmask);
    // How many outbounds of a profile tunnel through DNS, download legs included.
    int XrayXdnsOutboundCount(const Profile &profile);
    // The names that lead to the server.
    QStringList XrayXdnsNames(const QJsonObject &finalmask);

    // Rewrites the lists of texts that Xray 26.10.5 refuses, and the objects of 26.9.30, which it silently ignores.
    void UpgradeXdnsSettings(QJsonObject &mask);

    // Puts these addresses in place of the resolvers of every xdns mask. An address that was there keeps its settings.
    void SetXrayXdnsResolvers(QJsonObject &finalmask, const QJsonArray &addresses);

    namespace Checks {
        // Looks at the xdns masks. `at` is empty or ends with a dot.
        void XrayFinalmask(Validation::Issues &issues, const QString &at, const QJsonObject &finalmask, bool hasOwnResolvers = false);
        // About settings of QUIC for anything but Hysteria.
        QString XrayCongestion(const QJsonObject &quic);
    }
}
