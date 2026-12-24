// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Protocol.hpp"

#include <QByteArray>

class QIODevice;

namespace RemoteApi {
    // The server's end of the protocol on one connection: bytes from the network become messages, and answers become frames.
    // Knows nothing about time or limits on the number of messages.
    class SecureChannel {
    public:
        SecureChannel(QIODevice *device, const QByteArray &apiKey);

        // Sends the server's hello.
        void greet();

        enum class Event {
            NeedsMore,   // call again when more has arrived
            Greeted,     // the client's hello was good; that says nothing about its key yet
            Message,     // a genuine frame, so the client has the key
            BadVersion,  // from here on the connection is of no use
            BadLength,
            NotGenuine,
            UsedUp,      // a counter has reached its end; no number may be used twice
        };
        // Takes from the device what belongs to the next event and nothing more.
        Event read(QByteArray &message);

        // False when the counter has reached its end.
        bool send(const QByteArray &message);

    private:
        Event readHello();

        QIODevice *device;
        QByteArray apiKey;
        QByteArray serverRandom;
        SessionKeys keys; // empty until the client's hello

        // The frame that is arriving.
        QByteArray header;
        quint32 length = 0;
        QByteArray sealed;

        quint64 received = 0;
        quint64 sent = 0;
    };
}
