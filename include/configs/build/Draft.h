// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

#include <map>
#include <memory>

#include "include/base/App.h"
#include "include/configs/AutoSelectorPlan.h"
#include "include/configs/ConfigBuild.h"
#include "include/configs/build/Bridges.h"
#include "include/database/entities/Profile.h"
#include "include/database/entities/RouteProfile.h"

namespace Configs::Building {
    using ProfilePtr = std::shared_ptr<Profile>;

    // Conditions on a site, sorted the way a rule wants them.
    struct Selectors {
        QJsonArray ruleSets;
        QJsonArray domains;
        QJsonArray suffixes;
        QJsonArray keywords;
        QJsonArray regexes;

        [[nodiscard]] bool hasInline() const {
            return !domains.isEmpty() || !suffixes.isEmpty() || !keywords.isEmpty() || !regexes.isEmpty();
        }
    };

    // What DNS has to know about the routing set.
    struct DnsGround {
        struct Conditional {
            QString server;
            QJsonObject conditions;
            Selectors selectors;
        };

        // The set names sites for this side, even if none of them could be read.
        bool hasDirectSites = false;
        bool hasProxySites = false;
        Selectors direct;
        Selectors proxy;
        QList<Conditional> conditional;
    };

    // What Tun leaves alone.
    struct TunGround {
        QJsonArray directSets;
        QJsonArray directRanges;
        QStringList privateRanges;
        bool privateRangesAsSet = false;
    };

    // Servers and rule sets the routing set refers to.
    struct RouteGround {
        // The sites that the user has put on «Через VPN», as Xray writes them: "full:…", "domain:…".
        QStringList wantedSites;
        QStringList wantedAddresses;

        struct WayOut {
            QList<int> hopIDs;
            ProfilePtr chain; // the chain profile the rule names, if it names one
            ProfilePtr profile;
        };

        struct Auxiliary {
            QList<int> hopIDs;
            QList<int> innerHops; // places in hopIDs that rules also refer to
            ProfilePtr endpoint;
        };

        QList<std::pair<QString, QString>> ruleSets; // tag, address
        std::map<int, QString> tagOf;                // profile id to outbound tag
        QList<WayOut> waysOut;
        QList<Auxiliary> auxiliaries;
        QStringList endpointOrder; // endpoints in the order the rules name them
        bool adblock = false;
    };

    // What the hops of a chain ask of the rest of the configuration.
    struct HopNeeds {
        QMap<QString, QString> echResolvers; // DNS server tag to the address it stands for
        QStringList dnsTunnelDomains;
        QMap<QString, QString> vpnEndpoints; // endpoint tag to its protocol
        QString strictVpn;                   // the endpoint whose DNS replaces the remote one
        QStringList vpnGates;                // endpoints that take no traffic before they are up

        void merge(const HopNeeds &later);
    };

    // Everything known while one configuration is being put together.
    struct Draft {
        enum class Purpose { Run, Test };

        Purpose purpose = Purpose::Run;
        [[nodiscard]] bool isRun() const { return purpose == Purpose::Run; }
        // A test shares the computer with a running connection, so its DNS must not go through Tun.
        [[nodiscard]] bool dnsAvoidsTun() const { return isTun || !isRun(); }
        // On macOS the system asks a listener of ours instead of its own resolver.
        [[nodiscard]] bool isServingSystemDns() const { return os == Darwin && isTun && isRun(); }

        osType os = getOS();
        bool isTun = false;
        bool hasLayerThreeBridge = false;
        bool isSystemdResolved = false;
        bool isProxyOnXray = false;

        ProfilePtr server;
        int routeId = -1;
        RouteDns dns;
        bool isDnsOfRoute = false;

        DnsGround dnsGround;
        TunGround tunGround;
        RouteGround routeGround;

        QJsonArray outbounds;
        QJsonArray endpoints;
        QJsonArray xrayOutbounds;
        HopNeeds needs;
        QStringList vpnAuxiliaries;
        BridgeSet bridges;

        std::shared_ptr<BuildConfigResult> result = std::make_shared<BuildConfigResult>();

        // A selector is planned once, however many parts of the configuration ask about it.
        AutoSelectorPlan planOf(const ProfilePtr &selector) const;

    private:
        mutable QHash<int, AutoSelectorPlan> plans_;
    };
} // namespace Configs::Building
