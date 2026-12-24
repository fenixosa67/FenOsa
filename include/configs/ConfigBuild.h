// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

#include "include/configs/RouteRuleOrigin.h"
#include "include/database/entities/Profile.h"

namespace Configs {
    // The helper program a server may bring along.
    class ExtraCoreData {
    public:
        QString path;
        QString args;
        QString config;
        bool noLog = false;
    };

    // Servers the traffic of one outbound is counted for.
    struct TrafficChainGroup {
        QString watchTag;
        QList<std::shared_ptr<Profile>> profiles;
    };

    struct AutoSelectorBuildInfo {
        QString groupTag;
        std::shared_ptr<Profile> profile;
        QList<QPair<QString, std::shared_ptr<Profile>>> members;
        bool upstream = false; // the members are reached through other servers
    };

    // A configuration to connect with.
    class BuildConfigResult {
    public:
        QString error;
        QJsonObject coreConfig;
        QString tunIPv4CIDR;

        bool isXrayNeeded = false;
        QJsonObject xrayConfig;      // ours, or the server's own full one with our parts added
        QStringList xrayFullConfigs; // other servers' full ones, an instance of Xray each
        QString xrayDnsStrategy;     // how Xray looks up names; empty without Xray

        std::shared_ptr<ExtraCoreData> extraCoreData = std::make_shared<ExtraCoreData>();

        QList<TrafficChainGroup> chainGroups;
        QList<AutoSelectorBuildInfo> autoSelectors;
        QMap<QString, int> vpnEndpointProfiles; // endpoint tag to profile
        QHash<QString, QString> outboundNames;  // tag a rule can name to the profile's name
        QSet<int> involvedProfiles;             // every profile that went into it

        int routeId = -1;                        // -1 when the server brings the whole configuration
        QList<RouteRuleOrigin> routeRuleOrigins; // one for each rule; empty in the same case
    };

    // Xray's "finalmask" takes long to come up, so the core gives such tests at least this much time.
    inline constexpr int kFinalMaskTestMinTimeoutMs = 10000;

    // Configurations to test several servers with.
    class BuildTestConfigResult {
    public:
        QString error;
        QJsonObject coreConfig;
        QStringList outboundTags;
        QMap<QString, int> tag2entID;
        QMap<int, QString> fullConfigs; // servers that bring a whole configuration, by profile id

        bool isXrayNeeded = false;
        QJsonObject xrayConfig;
        QStringList xrayFullConfigs;
        QString xrayDnsStrategy;
    };

    // The routing set is the one of the server's subscription unless another is named.
    std::shared_ptr<BuildConfigResult> BuildSingBoxConfig(const std::shared_ptr<Profile> &ent, std::optional<int> routeId = std::nullopt);
    std::shared_ptr<BuildTestConfigResult> BuildTestConfig(const QList<std::shared_ptr<Profile>> &profiles);

    // Whether the core takes the server. Spends no one-time code. `coreUnreachable` tells a core that
    // did not answer from a bad server.
    bool IsValid(const std::shared_ptr<Profile> &ent, bool *coreUnreachable = nullptr);

    // While one lives, IsValid() on this thread checks only what it can without the core.
    class ScopedOfflineValidation {
    public:
        ScopedOfflineValidation();
        ~ScopedOfflineValidation();
        ScopedOfflineValidation(const ScopedOfflineValidation &) = delete;
        ScopedOfflineValidation &operator=(const ScopedOfflineValidation &) = delete;
    };

    // An OpenVPN or OpenConnect server, or a chain that ends with one, can run next to the chosen
    // server for the rules that name it.
    bool CanBeAuxEndpoint(const std::shared_ptr<Profile> &ent);

    // The hops of such a chain before its last one that rules can name too, nearest to the end first.
    QList<int> AuxEndpointInnerHops(int endpointProfileID);
} // namespace Configs
