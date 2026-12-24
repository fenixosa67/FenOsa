// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>

#include <optional>

#include "include/configs/ConfigBuild.h"
#include "include/configs/build/Bridges.h"
#include "include/configs/build/Draft.h"

namespace Configs::Building {
    // Ports for the bridges of one chain. None, or zero after a failed search, means that the chain
    // looks for one itself.
    struct ChainPorts {
        int intoXray = -1;
        int outOfXray = -1;
        int intoWholeXray = -1;
    };

    // What a list of hops needs, known before the chain is built. The ports for many chains have to
    // be found in one go, a second search may return the same ones.
    struct HopSummary {
        bool isEnteringXray = false;
        bool isLeavingXray = false;
        bool isEndingInWholeXray = false;
        int coreChanges = 0;
        bool isContinuable = true; // nothing missing, and nothing that has to be the last hop

        // `isThroughSing`: the last hop is reached through something that sing-box runs.
        HopSummary(const QList<int> &hopIDs, bool isThroughSing);

        [[nodiscard]] int portCount() const { return isEnteringXray + isLeavingXray + isEndingInWholeXray; }
        ChainPorts takePorts(QList<int> &found) const;
    };

    // Servers that traffic passes one after another. The first one is where it leaves to the open
    // internet, the last one is the server the computer itself connects to.
    struct ChainRequest {
        QList<int> hopIDs;
        QString prefix;     // the hops are called "<prefix>-<number>"
        int firstNumber = 0;
        bool isMain = false;    // the first hop is "proxy"
        bool isWarpInFront = false; // the first hop is the WARP exit, the second can be named past it
        bool isAuxiliary = false;   // runs next to the main connection for some rules only
        bool isLinked = true;       // off when the hops are servers of their own, not a chain
        QSet<QString> namedTags;    // more hops that rules can name
        ChainPorts ports;
        bool isXrayBesideOthers = false; // the whole Xray configuration runs next to other instances

        // What the last hop is reached through, when that is built elsewhere.
        QString through;
        bool isThroughAskingDns = false;
    };

    struct ChainOutput {
        QString error;
        QString entryTag; // where to send traffic
        QJsonArray outbounds;
        QJsonArray endpoints;
        QJsonArray xrayOutbounds;
        QList<Bridge> bridges;
        QJsonObject wholeXray;
        std::optional<TrafficChainGroup> traffic;
        QMap<QString, int> vpnEndpointProfiles;
        HopNeeds needs;
    };

    ChainOutput BuildChain(const Draft &draft, const ChainRequest &request);

    // Puts a finished chain into the draft; the whole Xray configuration and the traffic group are
    // left to the caller.
    void AddChain(Draft &draft, const ChainOutput &chain);

    // Names the setting that still refers to a deleted server.
    QString MissingHopProblem(const Draft &draft, int id);

    // The hop looks up host names with the DNS rules instead of passing them on.
    bool AsksDnsRules(const Profile &hop);

    // Adds the server that the hop's ECH keys come from, if it needs one.
    void CollectEchResolver(HopNeeds &needs, const Profile &hop);
} // namespace Configs::Building
