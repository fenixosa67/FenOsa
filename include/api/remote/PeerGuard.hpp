// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QPair>
#include <QString>

namespace RemoteApi {
    struct Config;

    // The other end of a connection.
    struct Peer {
        // An IPv4 address stays one: a socket that serves IPv4 and IPv6 at once gives it as ::ffff:1.2.3.4.
        static Peer of(const QHostAddress &address);

        QHostAddress address;
        QString name; // the address as text
    };

    // Who may connect, and how often. Whoever keeps failing with the key is locked out for a while, except this device itself and
    // addresses that had the right key a short time ago: there an old client shares the address with a good one.
    //
    // `now` is in milliseconds and must never go back.
    class PeerGuard {
    public:
        static constexpr int maxConnections = 32;
        static constexpr int maxConnectionsPerPeer = 8;
        static constexpr int failuresUntilLockout = 5;
        static constexpr qint64 failuresCountForMs = 60 * 1000;
        static constexpr qint64 lockoutMs = 60 * 1000;
        static constexpr qint64 proofCountsForMs = 10 * 60 * 1000;
        static constexpr qint64 logIntervalMs = 60 * 1000;

        void setRules(const Config &config);
        // The one address the server listens on. Who connects from it is on this device. Null when it listens on several.
        void setOwnAddress(const QHostAddress &address);

        // ---- What a peer may do ----
        [[nodiscard]] bool isLocal(const Peer &peer) const;
        [[nodiscard]] bool isAllowed(const Peer &peer) const;
        [[nodiscard]] bool isAdmin(const Peer &peer) const;

        enum class Refusal { None, LockedOut, NotAllowed, TooMany };
        [[nodiscard]] Refusal refusalFor(const Peer &peer, qint64 now) const;

        // ---- What it did ----
        void connected(const Peer &peer);
        void disconnected(const Peer &peer);
        void provedKey(const Peer &peer, qint64 now);
        // True when the peer is locked out from now on.
        bool failed(const Peer &peer, qint64 now);

        // True when a line about the peer may go to the log: one a minute, or anybody could fill the log.
        bool takeLogTurn(const Peer &peer, qint64 now);

    private:
        struct Failures {
            QList<qint64> recent;
            qint64 lockedUntil = 0;
        };

        bool lan = false;
        bool adminLan = false;
        QList<QPair<QHostAddress, int>> allow;
        QHostAddress ownAddress;

        int openConnections = 0;
        QHash<QString, int> openByPeer;
        QHash<QString, Failures> failures;
        QHash<QString, qint64> provedAt;
        QHash<QString, qint64> loggedAt;
    };
}
