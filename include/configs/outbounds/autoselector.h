// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonArray>

#include "include/configs/parts/Server.h"

namespace Configs {
    // Picks the best server of whole groups. Who takes part is decided when the configuration is put together; the order
    // of the servers comes from the program's own measurements.
    class autoSelector : public Server {
    public:
        // Servers the core gets, ranked servers that are remembered.
        static constexpr int kMaxBuildLimit = 500, kPoolCap = 3000;
        static constexpr int kMinToleranceMs = 10;
        // How long the result of a measurement counts.
        static constexpr int kSuccessValiditySecs = 24 * 60 * 60, kFailureValiditySecs = 60 * 60;
        // What the core is told and nobody can set.
        static constexpr int kSampling = 10, kDialRetries = 2;
        static constexpr int kFailbackChecks = 3, kFailbackDelaySec = 60;
        static constexpr int kSiteMemoryMins = 60, kBalanceIntervalSec = 30;

        // In the order the user gave them.
        QList<int> gids;
        // A regular expression for the names; two-letter codes, "!" in front of those that are not wanted.
        QString nameFilter, countryFilter;
        int buildLimit = 300;

        // Empty: the address from the program's settings.
        QString testURL;
        // Asked without a server, to tell a dead server from a dead network.
        QString connectivityURL;
        int intervalSec = 300;
        int toleranceMs = 300;
        // 0: any latency will do.
        int maxRTTms = 0;
        // Servers that are kept checked, to change over at once.
        int expected = 3;
        bool interruptOnSwitch = true;

        // One server at a time keeps logins and the traffic counters right.
        bool balance = false;
        // "rotate" or "connection".
        QString balanceMode = QStringLiteral("rotate");
        // "latency" or "priority".
        QString strategy = QStringLiteral("latency");

        struct Tier {
            // -1: any group.
            int gid = -1;
            QString nameFilter;
        };
        // A server belongs to the first one that fits; the servers that fit none come last.
        QList<Tier> tiers;

        // Judge servers by the connections they carry as well.
        bool passive = false;

        // The ranked servers, best first, and when they were ranked.
        QList<int> pool;
        qint64 poolRankedAt = 0;
        // The server picked by hand, -1 for none.
        int pinnedID = -1;
        QList<int> lastBuilt;
        qint64 lastBuiltAt = 0;
        // Which servers were in use, the latest first.
        QJsonArray history;

        // Servers the core measures at every interval: those in reserve and a few that may replace them.
        [[nodiscard]] int ActiveSize() const;
        // Seconds between two rounds over everybody, when so many servers take part.
        [[nodiscard]] int BenchIntervalSec(int built) const;
        // Seconds between two looks at the server in use.
        [[nodiscard]] int WatchIntervalSec() const;
        [[nodiscard]] bool Prioritized() const { return strategy == QLatin1String("priority"); }
        [[nodiscard]] bool Tracks(int gid) const { return gids.contains(gid); }

        // Brings what an edited profile may hold back into its limits.
        void Normalize();
        void RecordHistory(const QList<int> &ids, const QHash<int, QString> &names, qint64 now);

        bool readSaved(const QJsonObject &object) override;
        [[nodiscard]] QJsonObject saved() const override;
        [[nodiscard]] BuildResult build() const override;
        void check(Validation::Issues &into) const override;
        [[nodiscard]] QString typeName() const override;
        // The names of its groups.
        [[nodiscard]] QString shownAddress() const override;
        // As good as its servers.
        [[nodiscard]] SecurityInfo security() const override { return {}; }
        [[nodiscard]] ServerTraits traits() const override { return {.hasAddress = false}; }
    };
} // namespace Configs
