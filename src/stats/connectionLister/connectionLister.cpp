// FenOsa · 2026-12-23 · GPL-3.0
#include "include/stats/connections/connectionLister.hpp"

#include "include/api/RPC.h"
#include "include/base/App.h"
#include "include/base/Threads.h"
#include "include/database/DatabaseManager.h"
#include "include/database/SettingsRepo.h"
#include "include/net/LocalNetwork.h"
#include "include/stats/traffic/TrafficStatsManager.hpp"

#include <QDateTime>
#include <QMutexLocker>

#include <algorithm>
#include <utility>

namespace Stats {
    namespace {
        constexpr unsigned long watchedPauseMs = 1000;
        constexpr unsigned long quietPauseMs = 5000;

        // With less time between two readings a few bytes would look like a burst.
        constexpr qint64 shortestReadingMs = 500;

        // The core remembers a closed connection for about 10 s, and reports it up to two looks after it was last seen open.
        constexpr qint64 unseenKeepMs = 30000;
        constexpr qint64 settledKeepMs = 15000;

        constexpr qint64 closedRowsKeepMs = 60000;
        constexpr qsizetype closedRowsMost = 1000;

        // Counters only grow; one that did not has begun anew.
        qint64 grownBy(qint64 now, qint64 before) { return std::max<qint64>(now - before, 0); }

        QString textOf(const std::optional<std::string> &value) { return QString::fromStdString(value.value_or(std::string())); }

        ConnectionMetadata rowOf(const libcore::ConnectionMetaData &reported, const QHash<QString, QString> &namesByTag) {
            ConnectionMetadata row;
            row.id = textOf(reported.id);
            row.createdAtMs = reported.created_at.value_or(0);
            row.closedAtMs = reported.closed_at.value_or(0);
            row.upload = reported.upload.value_or(0);
            row.download = reported.download.value_or(0);
            row.network = textOf(reported.network);
            row.protocol = textOf(reported.protocol);
            row.dest = textOf(reported.dest);
            row.domain = textOf(reported.domain);
            row.process = textOf(reported.process);
            row.processPath = textOf(reported.process_path);
            row.rule = textOf(reported.rule);
            row.ruleItem = textOf(reported.rule_item);

            row.outbound = textOf(reported.outbound);
            const auto name = namesByTag.value(row.outbound);
            row.outboundName = name.isEmpty() ? row.outbound : name;

            // With Tun this computer's own traffic comes from the address of the tunnel or of the network card, not from loopback.
            row.source = textOf(reported.source);
            const auto host = EndpointHost(row.source);
            row.sourceLocal = host.isEmpty() || LocalNetwork::IsOwnAddress(host);
            if (!row.sourceLocal) row.sourceDisplay = host;
            return row;
        }

        bool comesFirst(const ConnectionMetadata &one, const ConnectionMetadata &other) {
            const bool open = one.closedAtMs == 0;
            if (open != (other.closedAtMs == 0)) return open;
            if (one.createdAtMs != other.createdAtMs) return one.createdAtMs > other.createdAtMs;
            return one.id < other.id; // the core lists them in any order
        }

        void addToApplication(const ConnectionMetadata &row, const ConnectionLedger::Amount &amount) {
            if (amount.upload == 0 && amount.download == 0) return;
            const bool direct = row.outbound == QLatin1String("direct") || row.outbound == QLatin1String("l3-direct");
            trafficStatsManager->AddAppDelta(row.process.isEmpty() ? QStringLiteral("Unknown") : row.process, row.processPath, amount.upload,
                                             amount.download, direct);
        }
    }

    ConnectionLister *connection_lister = new ConnectionLister;

    QString EndpointHost(const QString &endpoint) {
        if (!endpoint.startsWith(QLatin1Char('['))) return endpoint.left(endpoint.lastIndexOf(QLatin1Char(':')));
        const auto end = endpoint.indexOf(QLatin1Char(']'));
        return end < 0 ? endpoint.mid(1) : endpoint.mid(1, end - 1);
    }

    // ---- ConnectionSpeeds ----

    void ConnectionSpeeds::enter(ConnectionMetadata &row, qint64 nowMs) {
        Reading reading{row.upload, row.download, nowMs, 0, 0};
        if (const auto last = before.constFind(row.id); last != before.constEnd()) {
            const auto elapsed = nowMs - last->atMs;
            if (elapsed < shortestReadingMs) {
                reading = *last;
            } else {
                reading.uploadSpeed = grownBy(row.upload, last->upload) * 1000 / elapsed;
                reading.downloadSpeed = grownBy(row.download, last->download) * 1000 / elapsed;
            }
        }
        row.uploadSpeed = reading.uploadSpeed;
        row.downloadSpeed = reading.downloadSpeed;
        current.insert(row.id, reading);
    }

    void ConnectionSpeeds::finish() { before = std::exchange(current, {}); }

    // ---- ConnectionLedger ----

    ConnectionLedger::Amount ConnectionLedger::notCounted(const QString &id, qint64 upload, qint64 download) const {
        const auto counted = entries.value(id).counted;
        return {grownBy(upload, counted.upload), grownBy(download, counted.download)};
    }

    ConnectionLedger::Amount ConnectionLedger::open(const QString &id, qint64 upload, qint64 download, qint64 nowMs) {
        const auto amount = notCounted(id, upload, download);
        entries.insert(id, {{upload, download}, nowMs});
        return amount;
    }

    ConnectionLedger::Amount ConnectionLedger::close(const QString &id, qint64 upload, qint64 download, qint64 nowMs) {
        const auto amount = notCounted(id, upload, download);
        entries.remove(id);
        settled.insert(id, nowMs);
        return amount;
    }

    void ConnectionLedger::forgetOld(qint64 nowMs) {
        entries.removeIf([nowMs](const auto &entry) { return nowMs - entry.value().atMs > unseenKeepMs; });
        settled.removeIf([nowMs](const auto &entry) { return nowMs - entry.value() > settledKeepMs; });
    }

    // ---- ConnectionLister: what others call ----

    void ConnectionLister::ForceUpdate() {
        const QMutexLocker locker(&wakeMutex);
        forced = true;
        wake.wakeAll();
    }

    void ConnectionLister::SetApiWatch(bool watch) {
        if (watched.exchange(watch) || !watch) return;
        const QMutexLocker locker(&wakeMutex);
        wake.wakeAll();
    }

    void ConnectionLister::SetApiSink(ApiSink receiver) { apiSink = std::move(receiver); }

    void ConnectionLister::SetOutboundNames(const QHash<QString, QString> &names) {
        const QMutexLocker locker(&namesMutex);
        namesByTag = names;
    }

    // ---- ConnectionLister: the loop ----

    bool ConnectionLister::sleep() {
        const QMutexLocker locker(&wakeMutex);
        if (!forced) wake.wait(&wakeMutex, watched ? watchedPauseMs : quietPauseMs);
        return std::exchange(forced, false);
    }

    void ConnectionLister::Loop() {
        while (true) {
            // Somebody has just closed connections and wants to see it, whatever the settings say.
            const bool wanted = sleep();
            if (wanted || (!suspend && Configs::dataManager->settingsRepo->enable_stats)) look();
            else closedRows.clear(); // they are of a run that is over
        }
    }

    void ConnectionLister::look() {
        const bool forApi = watched;
        if (!forApi) {
            closedRows.clear();
            closedComplete = false;
        }
        // The first list for the API begins with every closed connection that the core remembers.
        const bool fromStart = forApi && !closedComplete;
        const auto answer = API::defaultClient->QueryConnections(fromStart ? 0 : closedSeen);
        if (const auto number = answer.closed_seq.value_or(0); number != 0) { // it is 0 when the core has not answered
            closedSeen = number;
            closedComplete = forApi;
        }

        const auto nowMs = MonotonicMs();
        const auto epochMs = QDateTime::currentMSecsSinceEpoch();
        QHash<QString, QString> names;
        {
            const QMutexLocker locker(&namesMutex);
            names = namesByTag;
        }

        QList<ConnectionMetadata> rows;
        rows.reserve(static_cast<qsizetype>(answer.active.size()));
        for (const auto &reported : answer.active) {
            auto row = rowOf(reported, names);
            speeds.enter(row, nowMs);
            addToApplication(row, ledger.open(row.id, row.upload, row.download, nowMs));
            rows << std::move(row);
        }
        speeds.finish();

        for (const auto &reported : answer.closed) {
            const auto row = rowOf(reported, names);
            const bool known = ledger.isSettled(row.id);
            if (!known) addToApplication(row, ledger.close(row.id, row.upload, row.download, nowMs));
            if (forApi && (fromStart || !known)) closedRows << row;
        }
        ledger.forgetOld(nowMs);

        if (forApi) deliver(std::move(rows), epochMs);
    }

    void ConnectionLister::deliver(QList<ConnectionMetadata> rows, qint64 epochMs) {
        closedRows.removeIf([epochMs](const ConnectionMetadata &row) { return epochMs - row.closedAtMs > closedRowsKeepMs; });
        if (const auto tooMany = closedRows.size() - closedRowsMost; tooMany > 0) closedRows.remove(0, tooMany);

        rows << closedRows;
        std::sort(rows.begin(), rows.end(), comesFirst);
        if (rows.size() > kSnapshotMaxRows) rows.resize(kSnapshotMaxRows);
        runOnUiThread([this, rows = std::move(rows), epochMs] {
            if (apiSink) apiSink(rows, epochMs);
        });
    }
}
