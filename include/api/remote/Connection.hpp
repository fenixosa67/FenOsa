// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Message.hpp"
#include "include/api/remote/PeerGuard.hpp"
#include "include/api/remote/SecureChannel.hpp"

#include <QByteArray>
#include <QObject>
#include <QTimer>

class QTcpSocket;

namespace RemoteApi {
    // One client. It is served one request at a time: the next one is read when the answer to the last has left for the network.
    // Who sends more in the meantime is held back by TCP, because the buffer for reading is small.
    class Connection : public QObject {
    public:
        // What the listener gets to know. The connection may be closed from inside these calls.
        class Observer {
        public:
            virtual ~Observer() = default;
            virtual void keyProved(Connection &connection) = 0;
            // To be answered with send(), now or later.
            virtual void received(Connection &connection, const QByteArray &message) = 0;
            // The client does not speak the protocol or has a wrong key. It is closed right after this.
            virtual void misbehaved(Connection &connection, const QString &reason) = 0;
            // The last call. The object is deleted when control is back in the event loop.
            virtual void closed(Connection &connection) = 0;
        };

        Connection(quint64 id, const Peer &peer, QTcpSocket *socket, const QByteArray &apiKey, Observer *observer, QObject *parent);

        void start();
        // An answer that is too long for a frame becomes error 500.
        void send(const Response &response);
        // Waits until the last answer is out.
        void flush(int timeoutMs);
        void close();

        const quint64 id;
        const Peer peer;
        // The number of the request that waits for its answer, or 0.
        [[nodiscard]] quint64 openRequest() const { return phase == Phase::Answering ? requests : 0; }

    private:
        enum class Phase { Greeting, Reading, Answering, Closed };

        void readMore();
        // False when reading has to stop.
        bool handle(SecureChannel::Event event, const QByteArray &message);

        QTcpSocket *socket;
        Observer *observer;
        SecureChannel channel;
        QTimer patience;
        Phase phase = Phase::Greeting;
        quint64 requests = 0;
    };
}
