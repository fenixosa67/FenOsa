// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/StatsService.h"

#include "include/api/RPC.h"
#include "include/base/Threads.h"
#include "include/configs/generate.h"
#include "include/engine/ThreadCheck.h"
#include "include/stats/traffic/TrafficLooper.hpp"
#include "include/stats/traffic/TrafficStatsManager.hpp"

#include <QThread>

#include <utility>

namespace Engine {
    namespace {
        constexpr int statsWatchMs = 10000;

        // Waits for the core.
        ConnectionCloseResult closeNow(const QStringList &ids) {
            ConnectionCloseResult result;
            result.error = API::defaultClient->CloseConnections(&result.rpcOK, ids, &result.closed);
            // So that they are gone from the list at once.
            if (result.rpcOK && result.error.isEmpty()) Stats::connection_lister->ForceUpdate();
            return result;
        }
    }

    StatsService::StatsService(QObject *parent) : QObject(parent) {
        Stats::SetStatsSink(this);

        watch.setSingleShot(true);
        watch.setInterval(statsWatchMs);
        connect(&watch, &QTimer::timeout, this, [this] {
            Stats::connection_lister->SetApiWatch(false);
            watched = {};
        });
        Stats::connection_lister->SetApiSink([this](const QList<Stats::ConnectionMetadata> &rows, qint64 polledAtMs) {
            ENGINE_CHECK_MAIN_THREAD();
            // Otherwise it was on its way when the watch ran out.
            if (watch.isActive()) watched = {rows, polledAtMs};
        });
    }

    StatsService::~StatsService() {
        // What the loops have queued for the main thread looks there for a sink, and finds none.
        if (Stats::CurrentStatsSink() == this) Stats::SetStatsSink(nullptr);
        Stats::connection_lister->SetApiSink({});
        Stats::connection_lister->SetApiWatch(false);
    }

    // ---- A run ----

    void StatsService::startLoops() {
        ENGINE_CHECK_MAIN_THREAD();
        if (std::exchange(loopsStarted, true)) return;
        runOnNewThread([] { Stats::trafficLooper->Loop(); });
        runOnNewThread([] { Stats::connection_lister->Loop(); });
    }

    void StatsService::beginRun(const QList<Configs::TrafficChainGroup> &chainGroups) {
        Stats::trafficLooper->BeginRun(chainGroups);
        Stats::connection_lister->suspend = false;
    }

    void StatsService::setOutboundNames(const QHash<QString, QString> &names) {
        Stats::connection_lister->SetOutboundNames(names);
    }

    void StatsService::endRun() {
        Stats::connection_lister->suspend = true;
        Stats::trafficLooper->EndRun();
        Stats::trafficStatsManager->Flush();
    }

    // ---- Connections ----

    void StatsService::clearConnectionList() {
        const auto clear = [this] { watched = {}; };
        if (QThread::currentThread() == thread()) clear();
        else QMetaObject::invokeMethod(this, clear, Qt::QueuedConnection);
    }

    void StatsService::closeConnections(const QStringList &ids, const std::function<void(const ConnectionCloseResult &)> &done) {
        if (ids.isEmpty()) {
            runOnUiThread([done] { done({.rpcOK = true}); });
            return;
        }
        runOnNewThread([ids, done] {
            const auto result = closeNow(ids);
            runOnUiThread([done, result] { done(result); });
        });
    }

    void StatsService::watchConnections() {
        ENGINE_CHECK_MAIN_THREAD();
        Stats::connection_lister->SetApiWatch(true);
        watch.start();
    }

    // ---- Traffic ----

    std::optional<LiveRates> StatsService::freshLiveRates(qint64 maxAgeMs) const {
        if (!sinceRates.isValid() || sinceRates.hasExpired(maxAgeMs)) return std::nullopt;
        return rates;
    }

    void StatsService::onTrafficSample(const Stats::TrafficSample &sample) {
        ENGINE_CHECK_MAIN_THREAD();
        rates.proxyUp = static_cast<qint64>(sample.proxyUp);
        rates.proxyDown = static_cast<qint64>(sample.proxyDown);
        rates.directUp = static_cast<qint64>(sample.directUp);
        rates.directDown = static_cast<qint64>(sample.directDown);
        sinceRates.start();
        emit trafficSampled(sample);
    }
}
