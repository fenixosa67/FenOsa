// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/PeerGuard.hpp"

#include "include/api/remote/Server.hpp"

#include <algorithm>

namespace RemoteApi {
    namespace {
        // From here on, what no longer counts is thrown out before something is added.
        constexpr int crowdedPeerTable = 1024;

        void dropOldTimes(QHash<QString, qint64> &times, qint64 now, qint64 countsFor) {
            if (times.size() < crowdedPeerTable) return;
            times.removeIf([&](QHash<QString, qint64>::iterator entry) { return now - entry.value() >= countsFor; });
        }

        bool isStillRecent(const QHash<QString, qint64> &times, const QString &peer, qint64 now, qint64 countsFor) {
            const auto found = times.constFind(peer);
            return found != times.constEnd() && now - *found < countsFor;
        }
    }

    Peer Peer::of(const QHostAddress &address) {
        bool isIPv4 = false;
        const auto number = address.toIPv4Address(&isIPv4);
        const auto plain = isIPv4 ? QHostAddress(number) : address;
        return {.address = plain, .name = plain.toString()};
    }

    void PeerGuard::setRules(const Config &config) {
        lan = config.lan;
        adminLan = config.adminLan;
        allow = config.allow;
    }

    void PeerGuard::setOwnAddress(const QHostAddress &address) { ownAddress = address; }

    // ---- What a peer may do ----

    // Nobody outside can pretend to have a local address: systems drop such packets, and the answers would not get back.
    bool PeerGuard::isLocal(const Peer &peer) const {
        return peer.address.isLoopback() || (!ownAddress.isNull() && peer.address == ownAddress);
    }

    bool PeerGuard::isAllowed(const Peer &peer) const {
        if (isLocal(peer)) return true;
        if (!lan) return false;
        return allow.isEmpty() || std::any_of(allow.begin(), allow.end(), [&peer](const auto &subnet) { return peer.address.isInSubnet(subnet); });
    }

    bool PeerGuard::isAdmin(const Peer &peer) const { return adminLan || isLocal(peer); }

    PeerGuard::Refusal PeerGuard::refusalFor(const Peer &peer, qint64 now) const {
        const bool local = isLocal(peer);
        const auto record = failures.constFind(peer.name);
        if (!local && record != failures.constEnd() && record->lockedUntil > now) return Refusal::LockedOut;
        if (!isAllowed(peer)) return Refusal::NotAllowed;
        if (openConnections >= maxConnections) return Refusal::TooMany;
        if (!local && openByPeer.value(peer.name) >= maxConnectionsPerPeer) return Refusal::TooMany;
        return Refusal::None;
    }

    // ---- What it did ----

    void PeerGuard::connected(const Peer &peer) {
        ++openConnections;
        ++openByPeer[peer.name];
    }

    void PeerGuard::disconnected(const Peer &peer) {
        --openConnections;
        if (--openByPeer[peer.name] <= 0) openByPeer.remove(peer.name);
    }

    void PeerGuard::provedKey(const Peer &peer, qint64 now) {
        if (isLocal(peer)) return;
        dropOldTimes(provedAt, now, proofCountsForMs);
        provedAt.insert(peer.name, now);
    }

    bool PeerGuard::failed(const Peer &peer, qint64 now) {
        if (isLocal(peer)) return false;
        const auto counts = [now](qint64 at) { return now - at < failuresCountForMs; };
        if (failures.size() >= crowdedPeerTable) {
            failures.removeIf([&](QHash<QString, Failures>::iterator entry) {
                return entry->lockedUntil <= now && (entry->recent.isEmpty() || !counts(entry->recent.constLast()));
            });
        }
        auto &record = failures[peer.name];
        record.recent.removeIf([&](qint64 at) { return !counts(at); });
        record.recent << now;
        if (record.recent.size() < failuresUntilLockout) return false;
        record.recent.clear();
        if (isStillRecent(provedAt, peer.name, now, proofCountsForMs)) return false;
        record.lockedUntil = now + lockoutMs;
        return true;
    }

    bool PeerGuard::takeLogTurn(const Peer &peer, qint64 now) {
        if (isStillRecent(loggedAt, peer.name, now, logIntervalMs)) return false;
        dropOldTimes(loggedAt, now, logIntervalMs);
        loggedAt.insert(peer.name, now);
        return true;
    }
}
