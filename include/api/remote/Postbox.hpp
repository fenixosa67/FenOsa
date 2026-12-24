// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Message.hpp"

#include <QMutex>

#include <functional>
#include <memory>

class QObject;

namespace RemoteApi {
    // Which request an answer belongs to.
    struct Address {
        quint64 connection = 0;
        quint64 request = 0; // counted per connection
    };

    // Brings answers from any thread to the thread of the listener, and does nothing once the listener is gone.
    class Postbox {
    public:
        // `deliver` runs on the thread of `receiver`.
        Postbox(QObject *receiver, std::function<void(const Address &, const Response &)> deliver);

        // The first answer is delivered. When every copy of the responder is gone without one, the client gets error 500.
        static Responder responderFor(const std::shared_ptr<Postbox> &postbox, const Address &address);

        void post(const Address &address, const Response &response);
        // To be called by the receiver before it goes away.
        void close();

    private:
        QMutex mutex;
        QObject *receiver; // under the lock; null when closed
        const std::function<void(const Address &, const Response &)> deliver;
    };
}
