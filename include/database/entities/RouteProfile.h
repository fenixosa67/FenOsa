// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/RouteDns.h"
#include "include/database/entities/RouteRule.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <map>
#include <memory>
#include <optional>

namespace Configs {
    inline constexpr int INVALID_ID = -99999;

    // Where a line of a simple list goes: to the list of the action or, with a server, to the own rules of that server.
    struct SimpleTarget {
        simpleAction action = proxy;
        int serverID = INVALID_ID;

        [[nodiscard]] bool isServer() const { return serverID >= 0; }
        bool operator==(const SimpleTarget &) const = default;
    };

    // A routing profile: rules in their order, and what is to be done with the rest.
    class RouteProfile {
    public:
        int id = -1;
        QString name;
        QList<std::shared_ptr<RouteRule>> Rules;
        int defaultOutboundID = proxyID;

        // Instead of rules, the whole `route` section of sing-box as text, with numbers of server profiles for outbounds (RawRoute.h).
        bool isRaw = false;
        QString rawRoute;
        bool preventModifications = false; // or the build adds to it what the program itself needs

        // It has a source, whose updates replace the rules that came from it. The user's own rules and the name stay.
        bool isRemote = false;
        QString remoteURL;
        bool autoUpdate = false;
        qint64 remoteLastUpdate = 0; // seconds
        // Such a source can be a subscription: the number of its group, or -1. Never shared.
        int source_gid = -1;
        bool listFallback = false;
        [[nodiscard]] bool useAllWhenEmpty() const;

        // Server profiles that run along with it as endpoints.
        QList<int> endpointProfileIDs;
        // Those of them that are chains whose inner hops take traffic as well.
        QList<int> innerHopEndpointIDs;

        // Its own DNS settings. They are kept while they are switched off.
        bool customDns = false;
        std::optional<RouteDns> dns;
        [[nodiscard]] std::optional<RouteDns> ActiveDns() const { return customDns ? dns : std::nullopt; }

        RouteProfile() = default;
        RouteProfile(const RouteProfile &other); // with its own copies of the rules
        RouteProfile &operator=(const RouteProfile &) = delete;

        static std::shared_ptr<RouteProfile> GetDefaultChain(); // what a new database starts with

        // --- For the build

        // The rules for the core. `outboundMap` has the tags of outbounds by number; `sourceIndexes` gets the place in Rules of each one,
        // or -1 for the ad-block rule that is not among them. Empty when there is a server that is gone.
        [[nodiscard]] QJsonArray get_route_rules(bool forView = false, const std::map<int, QString> &outboundMap = {}, QList<int> *sourceIndexes = nullptr) const;
        [[nodiscard]] QList<int> get_used_outbounds() const;
        // What to call a rule in a message.
        [[nodiscard]] QString RuleLabel(qsizetype index) const;

        // The sites ("domain:…", "ruleset:geosite-…") and addresses of rules that go directly or through the proxy, for DNS and Tun.
        // Only of rules that hold for every app on every network.
        [[nodiscard]] QStringList get_direct_sites() const;
        [[nodiscard]] QStringList get_proxy_sites() const;
        [[nodiscard]] QStringList get_direct_ips() const;

        // The sites that are to be looked up before all others: first those on the lists of the user, on any network, then those of
        // rules that hold on certain Wi-Fi networks, and those networks as DNS rules take them.
        struct ConditionalSites {
            int outboundID;
            QJsonObject conditions;
            QStringList sites;
        };
        [[nodiscard]] QList<ConditionalSites> get_conditional_sites() const;

        // Addresses that do not go directly, so Tun must not leave them out. Those in rule sets are not known here.
        [[nodiscard]] QStringList get_hijacked_ips() const;

        // --- Endpoints

        static std::shared_ptr<RouteRule> MakeEndpointRule(int endpointProfileID);
        // Everything that needs such a rule: the endpoints, each followed by its inner hops if they take traffic.
        [[nodiscard]] QList<int> endpointRuleTargets() const;
        // Leaves one rule for each, and none for others.
        void SyncEndpointRules();

        // --- Simple rules: lists of lines such as "suffix:example.com" (SimpleRules.cpp)

        static std::shared_ptr<RouteRule> NewSimpleRule(ruleType type); // empty; none for a type that is not simple
        [[nodiscard]] static RuleIssue CheckSimpleRule(const QString &line);

        // The whole text of an action, a line each.
        [[nodiscard]] QString GetSimpleRules(simpleAction action) const;
        // Replaces it. Returns what was wrong with the lines that were left out, where `label` stands for the action.
        QString UpdateSimpleRules(const QString &content, simpleAction action, const QString &label = {});

        // Single lines. The own rules of a server are the user's rules that send nothing but addresses, process names or process paths
        // to it, no matter how they were made.
        bool AppendSimpleRule(const QString &line, const SimpleTarget &target, QString *why = nullptr);

    private:
        [[nodiscard]] QList<std::shared_ptr<RouteRule>> rulesOf(const SimpleTarget &target, SimpleKind kind) const;
        std::shared_ptr<RouteRule> newServerRule(int serverID, SimpleKind kind) const;
    };
}
