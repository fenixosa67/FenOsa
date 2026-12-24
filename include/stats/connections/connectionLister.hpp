// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QHash>
#include <QList>
#include <QMutex>
#include <QString>
#include <QWaitCondition>

#include <atomic>
#include <functional>


namespace Stats {
    // The host of "1.2.3.4:5678" or "[fe80::1]:5678". Without brackets only the last colon can be the one before the port.
    QString EndpointHost(const QString &endpoint);

    struct ConnectionMetadata {
        QString id;
        qint64 createdAtMs = 0; // since 1970, by the core's clock
        qint64 closedAtMs = 0;  // 0: still open
        qint64 upload = 0;
        qint64 download = 0;
        qint64 uploadSpeed = 0; // bytes per second
        qint64 downloadSpeed = 0;
        QString network;
        QString protocol;
        QString dest;
        QString domain;
        QString process; // the file name alone
        QString processPath;
        QString outbound;     // the core's tag
        QString outboundName; // of the profile behind the tag; the tag where there is none
        QString source;        // address and port; empty: unknown
        bool sourceLocal = false; // opened by this computer, or unknown
        QString sourceDisplay; // the address of another computer
        QString rule;          // that decided; empty: none did, it is the default route
        QString ruleItem;      // the part of the rule that matched, where the core can tell
    };

    // How fast connections are, from their counters.
    class ConnectionSpeeds {
    public:
        // One list of the core: enter() for each connection in it, then finish(), which forgets those that were not in it.
        void enter(ConnectionMetadata &row, qint64 nowMs);
        void finish();

    private:
        struct Reading {
            qint64 upload = 0, download = 0, atMs = 0;
            qint64 uploadSpeed = 0, downloadSpeed = 0;
        };
        QHash<QString, Reading> before, current;
    };

    // What each application has transferred since it was last asked. A connection is counted to its last byte, and only once,
    // though the core can report a closed one again, or leave it out for a moment between "open" and "closed".
    class ConnectionLedger {
    public:
        struct Amount {
            qint64 upload = 0, download = 0;
        };
        Amount open(const QString &id, qint64 upload, qint64 download, qint64 nowMs);
        // Asked for once per connection: see isSettled().
        Amount close(const QString &id, qint64 upload, qint64 download, qint64 nowMs);
        [[nodiscard]] bool isSettled(const QString &id) const { return settled.contains(id); }
        void forgetOld(qint64 nowMs);

    private:
        struct Entry {
            Amount counted;
            qint64 atMs = 0;
        };
        [[nodiscard]] Amount notCounted(const QString &id, qint64 upload, qint64 download) const;

        QHash<QString, Entry> entries;
        QHash<QString, qint64> settled; // closed ones, with the time
    };

    // Asks the core for its connections, adds their traffic to the statistics of the applications, and hands out the list.
    class ConnectionLister {
    public:
        // Whether a profile runs. Without one nothing is asked, except after ForceUpdate().
        std::atomic<bool> suspend{true};

        // On a thread of its own; does not return.
        void Loop();

        // The other functions can be called from any thread, and none of them waits for the core.

        // Asks at once, also when the statistics are switched off.
        void ForceUpdate();

        // A list each second for the receiver. Otherwise it is asked for more rarely, and for the statistics alone.
        void SetApiWatch(bool watch);

        // The open connections, then those closed within the last minute, each with the newest first; polledAtMs: since 1970.
        using ApiSink = std::function<void(const QList<ConnectionMetadata> &rows, qint64 polledAtMs)>;
        static constexpr qsizetype kSnapshotMaxRows = 2000;
        // Main thread only, and called there.
        void SetApiSink(ApiSink receiver);

        // The names of the running profiles by the core's tags.
        void SetOutboundNames(const QHash<QString, QString> &names);

    private:
        // Returns whether it was cut short by ForceUpdate().
        bool sleep();
        void look();
        void deliver(QList<ConnectionMetadata> rows, qint64 epochMs);

        QMutex wakeMutex;
        QWaitCondition wake;
        bool forced = false; // with wakeMutex
        std::atomic<bool> watched{false};

        QMutex namesMutex;
        QHash<QString, QString> namesByTag;

        ApiSink apiSink; // main thread

        // Of the loop alone.
        ConnectionSpeeds speeds;
        ConnectionLedger ledger;
        quint64 closedSeen = 0; // the core's number of the last closed connection it has told about
        // The core tells about a closed connection once, so they are kept here while somebody watches.
        QList<ConnectionMetadata> closedRows;
        bool closedComplete = false; // those the core still remembered from before are in it
    };

    extern ConnectionLister *connection_lister;
}
