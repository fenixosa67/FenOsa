// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Connection.hpp"
#include "include/api/remote/PeerGuard.hpp"
#include "include/api/remote/Server.hpp"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QTcpServer>

#include <functional>
#include <memory>

namespace RemoteApi {
    class Postbox;

    // The part of the server that has the sockets. It lives on the server's thread, and everything but the constructor runs there.
    class Listener : public QObject, private Connection::Observer {
    public:
        // Called on the listener's thread.
        struct Outlets {
            std::function<void(const ApplyResult &)> publish;
            std::function<void(const Request &, const Responder &)> request;
        };

        explicit Listener(const Outlets &outlets);
        ~Listener() override;

        ApplyResult apply(const Config &config);
        // Stops listening and closes everything, after the answers that are already written have got out.
        void finish();

    private:
        // ---- The port ----
        [[nodiscard]] bool isServedAlready(const Config &wanted) const;
        ApplyResult listen();
        void stopListening();

        // ---- The connections ----
        void admit(QTcpSocket *socket);
        void closeConnections(const std::function<bool(const Connection &)> &which);
        void deliver(quint64 connection, quint64 request, const Response &response);

        void keyProved(Connection &connection) override;
        void received(Connection &connection, const QByteArray &message) override;
        void misbehaved(Connection &connection, const QString &reason) override;
        void closed(Connection &connection) override;

        void logAbout(const Peer &peer, const QString &line);

        const Outlets outlets;
        QTcpServer tcp;
        std::shared_ptr<Postbox> postbox;
        QElapsedTimer clock;

        Config config;
        ApplyResult outcome; // of the last apply()
        PeerGuard guard;
        QHash<quint64, Connection *> connections;
        quint64 lastId = 0;
    };
}
