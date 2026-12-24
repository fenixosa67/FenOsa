// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include "include/configs/build/Draft.h"

namespace Configs::Building {
    // How a direct connection looks up the name of its server.
    QJsonObject DirectResolver();

    // The DNS server a hop fetches ECH keys from. Its tag follows from its address: chains are built
    // apart from each other, and two hops with the same resolver have to name the same server.
    QString EchResolverTag(const QString &resolver);

    // The person has written the whole DNS section by hand.
    bool HasOwnDnsObject(const Draft &draft);

    void WriteDns(Draft &draft, const HopNeeds &needs, const QStringList &vpnAuxiliaries);

    // For hops that joined after the DNS section was written.
    void AddEchServers(Draft &draft, const HopNeeds &needs);
} // namespace Configs::Building
