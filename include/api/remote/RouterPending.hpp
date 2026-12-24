// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Message.hpp"

#include <QPointer>
#include <QTimer>

#include <functional>
#include <memory>

namespace RemoteApi {
    // A request that is answered later: with what it waits for, or, when its time is up, with how things are then. Main thread.
    class Pending {
    public:
        // It lives until it is answered, or until `owner` goes; then the client hears that its request was dropped.
        static std::shared_ptr<Pending> start(QObject *owner, const Responder &respond, int timeoutMs, std::function<Response()> whenTimeIsUp);

        [[nodiscard]] bool isOpen() const { return respond != nullptr; }
        void answer(const Response &response); // only the first one counts

    private:
        Pending() = default;

        Responder respond; // empty once it has been answered
        std::function<Response()> whenTimeIsUp;
        QPointer<QTimer> timer; // goes with the owner
    };
    using PendingPtr = std::shared_ptr<Pending>;

    // For work that goes on when nobody waits for it any more, or never did: then an error goes to the user's log.
    void answerOrLog(const PendingPtr &pending, const Response &response);
}
