// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EngineTypes.h"
#include "include/stats/StatsSink.hpp"

#include <QElapsedTimer>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <optional>

namespace Configs {
    struct TrafficChainGroup;
}

namespace Engine {
    struct ConnectionSnapshot {
        QList<Stats::ConnectionMetadata> rows; // in the order of the API, not of the window
        qint64 updatedAtMs = 0; // since 1970; 0: not asked yet
    };

    struct ConnectionCloseResult {
        bool rpcOK = false; // the core has answered
        int closed = 0;
        QString error;
    };

    // The traffic and the connections of the profile that runs, for everyone who shows them. There can be only one of these, as it
    // takes the place where the loops deliver. Main thread, where nothing else is said.
    class StatsService final : public QObject, private Stats::StatsSink {
        Q_OBJECT

    public:
        explicit StatsService(QObject *parent = nullptr);
        ~StatsService() override;

        // Once the core can be asked. Later calls do nothing.
        void startLoops();

        // Any thread. beginRun() after the core has started a profile, and the tags' names with it; endRun() when it has stopped,
        // which waits until the traffic is saved.
        void beginRun(const QList<Configs::TrafficChainGroup> &chainGroups);
        void setOutboundNames(const QHash<QString, QString> &names);
        void endRun();

        // Any thread; at once on the main one.
        void clearConnectionList();

        // Any thread, and does not wait; `done` runs on the main one.
        static void closeConnections(const QStringList &ids, const std::function<void(const ConnectionCloseResult &)> &done);

        // The list for the API is kept up to date for a while after each watchConnections(), and is empty afterwards.
        void watchConnections();
        [[nodiscard]] ConnectionSnapshot connectionSnapshot() const { return watched; }

        // Nothing when the last ones are older than that.
        [[nodiscard]] std::optional<LiveRates> freshLiveRates(qint64 maxAgeMs) const;

    signals:
        void trafficSampled(const Stats::TrafficSample &sample);

    private:
        void onTrafficSample(const Stats::TrafficSample &sample) override;

        bool loopsStarted = false;
        LiveRates rates;
        QElapsedTimer sinceRates;
        ConnectionSnapshot watched;
        QTimer watch; // runs out when nobody asks any more
    };
}
