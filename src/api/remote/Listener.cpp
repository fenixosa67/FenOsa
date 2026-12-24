// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/Listener.hpp"

#include "include/api/remote/Postbox.hpp"
#include "include/base/UserLog.h"
#include "include/sys/KillSwitch.hpp"

#include <QDeadlineTimer>
#include <QTcpSocket>

namespace RemoteApi {
    namespace {
        constexpr int farewellMs = 1000; // for all connections together

        void logListener(const QString &line) { LogForUser(QStringLiteral("[API] ") + line); }

        bool isEveryAddress(const QHostAddress &address) {
            return address == QHostAddress::Any || address == QHostAddress::AnyIPv4 || address == QHostAddress::AnyIPv6;
        }

        QHostAddress addressToListenOn(const Config &config) {
            if (!config.address.isNull()) return config.address;
            return QHostAddress(config.lan ? QHostAddress::Any : QHostAddress::LocalHost);
        }

        QString listeningText(const QHostAddress &address, quint16 port) {
            if (isEveryAddress(address)) return Server::tr("Listening on port %1 (local network)").arg(port);
            const bool isIPv6 = address.protocol() == QAbstractSocket::IPv6Protocol;
            const auto host = isIPv6 ? QStringLiteral("[%1]").arg(address.toString()) : address.toString();
            return Server::tr("Listening on %1:%2").arg(host).arg(port);
        }

        QString bindErrorText(const QTcpServer &server, quint16 port) {
            if (server.serverError() == QAbstractSocket::AddressInUseError) return Server::tr("Port %1 is in use").arg(port);
            return Server::tr("Cannot listen on port %1: %2").arg(port).arg(server.errorString());
        }

        // Empty when the peer is welcome.
        QString refusalText(PeerGuard::Refusal refusal) {
            switch (refusal) {
                case PeerGuard::Refusal::None:
                    break;
                case PeerGuard::Refusal::LockedOut:
                    return Server::tr("Refused %1: too many failed attempts");
                case PeerGuard::Refusal::NotAllowed:
                    return Server::tr("Refused %1: not in the allowed addresses");
                case PeerGuard::Refusal::TooMany:
                    return Server::tr("Refused %1: too many connections");
            }
            return {};
        }
    }

    Listener::Listener(const Outlets &outlets)
        : outlets(outlets), tcp(this),
          postbox(std::make_shared<Postbox>(
              this, [this](const Address &address, const Response &response) { deliver(address.connection, address.request, response); })) {
        clock.start();
        connect(&tcp, &QTcpServer::newConnection, this, [this] {
            while (auto *socket = tcp.nextPendingConnection()) admit(socket);
        });
    }

    Listener::~Listener() { postbox->close(); }

    // ---- The port ----

    bool Listener::isServedAlready(const Config &wanted) const {
        return tcp.isListening() && wanted.enabled && wanted.port == config.port && wanted.lan == config.lan
               && wanted.address == config.address && wanted.key == config.key;
    }

    ApplyResult Listener::apply(const Config &wanted) {
        const bool stays = isServedAlready(wanted);
        const bool sameList = wanted.allow == config.allow;
        config = wanted;
        guard.setRules(config);
        if (stays) {
            if (!sameList) closeConnections([this](const Connection &connection) { return !guard.isAllowed(connection.peer); });
            return outcome;
        }
        closeConnections([](const Connection &) { return true; });
        stopListening();
        outcome = listen();
        outlets.publish(outcome);
        return outcome;
    }

    ApplyResult Listener::listen() {
        ApplyResult result;
        result.port = config.port;
        if (!config.enabled) {
            result.text = Server::tr("Off");
            return result;
        }
        if (config.key.size() != kKeySize) {
            result.state = ApplyResult::State::KeyInvalid;
            result.text = Server::tr("Not listening: the key is missing or invalid");
            return result;
        }

        result.address = addressToListenOn(config);
        if (tcp.listen(result.address, config.port)) {
            result.state = ApplyResult::State::Listening;
            result.text = listeningText(result.address, config.port);
            if (!config.address.isNull() && !isEveryAddress(config.address)) guard.setOwnAddress(Peer::of(config.address).address);
        } else {
            result.state = ApplyResult::State::BindFailed;
            result.error = tcp.serverError();
            result.text = bindErrorText(tcp, config.port);
        }
        // The kill switch lets answers out by their port, whichever program they come from. On this device they pass anyway.
        const bool needsOpening = tcp.isListening() && !result.address.isLoopback();
        Sys::KillSwitch::SetApiPort(needsOpening ? tcp.serverPort() : quint16(0));
        logListener(result.text);
        return result;
    }

    void Listener::stopListening() {
        if (!tcp.isListening()) return;
        tcp.close();
        guard.setOwnAddress({});
        Sys::KillSwitch::SetApiPort(0);
        logListener(Server::tr("Stopped listening"));
    }

    void Listener::finish() {
        stopListening();
        const QDeadlineTimer deadline(farewellMs);
        const auto open = connections.values();
        for (auto *connection : open) connection->flush(static_cast<int>(deadline.remainingTime()));
        closeConnections([](const Connection &) { return true; });
    }

    // ---- The connections ----

    void Listener::admit(QTcpSocket *socket) {
        const auto peer = Peer::of(socket->peerAddress());
        const auto refusal = refusalText(guard.refusalFor(peer, clock.elapsed()));
        if (!refusal.isEmpty()) {
            logAbout(peer, refusal.arg(peer.name));
            socket->abort();
            socket->deleteLater();
            return;
        }
        auto *connection = new Connection(++lastId, peer, socket, config.key, this, this);
        connections.insert(connection->id, connection);
        guard.connected(peer);
        connection->start();
    }

    void Listener::closeConnections(const std::function<bool(const Connection &)> &which) {
        const auto open = connections.values(); // closing changes the table
        for (auto *connection : open) {
            if (which(*connection)) connection->close();
        }
    }

    void Listener::deliver(quint64 id, quint64 request, const Response &response) {
        auto *connection = connections.value(id);
        if (connection != nullptr && connection->openRequest() == request) connection->send(response);
    }

    void Listener::keyProved(Connection &connection) { guard.provedKey(connection.peer, clock.elapsed()); }

    void Listener::received(Connection &connection, const QByteArray &message) {
        Request request;
        QString problem;
        if (!ParseRequest(message, &request, &problem)) {
            connection.send(Response::Error(400, QStringLiteral("bad_request"), problem));
            return;
        }
        request.peer = connection.peer.name;
        request.admin = guard.isAdmin(connection.peer);
        outlets.request(request, Postbox::responderFor(postbox, {.connection = connection.id, .request = connection.openRequest()}));
    }

    void Listener::misbehaved(Connection &connection, const QString &reason) {
        const auto &peer = connection.peer;
        logAbout(peer, Server::tr("Closed the connection from %1: %2").arg(peer.name, reason));
        if (!guard.failed(peer, clock.elapsed())) return;
        logListener(QStringLiteral("Refusing every connection from %1 for %2 s after %3 failed attempts; a client there probably still uses "
                                   "an old key")
                        .arg(peer.name, QString::number(PeerGuard::lockoutMs / 1000), QString::number(PeerGuard::failuresUntilLockout)));
    }

    void Listener::closed(Connection &connection) {
        connections.remove(connection.id);
        guard.disconnected(connection.peer);
    }

    void Listener::logAbout(const Peer &peer, const QString &line) {
        if (guard.takeLogTurn(peer, clock.elapsed())) logListener(line);
    }
}
