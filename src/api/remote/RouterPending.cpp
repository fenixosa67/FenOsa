// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterPending.hpp"

#include "include/api/remote/Router.hpp"
#include "include/base/UserLog.h"

#include <utility>

namespace RemoteApi {
    PendingPtr Pending::start(QObject *owner, const Responder &respond, int timeoutMs, std::function<Response()> whenTimeIsUp) {
        const PendingPtr pending(new Pending);
        pending->respond = respond;
        pending->whenTimeIsUp = std::move(whenTimeIsUp);
        pending->timer = new QTimer(owner);
        pending->timer->setSingleShot(true);
        // The timer holds the request until then, so nobody else has to.
        QObject::connect(pending->timer, &QTimer::timeout, owner, [pending] {
            if (pending->isOpen()) pending->answer(pending->whenTimeIsUp());
        });
        pending->timer->start(timeoutMs);
        return pending;
    }

    void Pending::answer(const Response &response) {
        if (!isOpen()) return;
        // Maybe called by the timer itself, which can go only later.
        if (timer != nullptr) {
            timer->stop();
            timer->deleteLater();
        }
        whenTimeIsUp = nullptr;
        std::exchange(respond, nullptr)(response);
    }

    void answerOrLog(const PendingPtr &pending, const Response &response) {
        if (pending != nullptr && pending->isOpen()) pending->answer(response);
        else if (response.status >= 400) LogForUser(Router::tr("[API] %1").arg(response.errorMessage));
    }
}
