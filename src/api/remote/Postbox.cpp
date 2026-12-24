// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/Postbox.hpp"

#include "include/api/remote/Server.hpp"

#include <QMetaObject>
#include <QMutexLocker>

#include <atomic>

namespace RemoteApi {
    namespace {
        class ReplySlip {
        public:
            ReplySlip(const std::shared_ptr<Postbox> &postbox, const Address &address) : postbox(postbox), address(address) {}
            ~ReplySlip() {
                answer(Response::Error(500, QStringLiteral("internal"), Server::tr("The request was dropped without an answer")));
            }
            Q_DISABLE_COPY_MOVE(ReplySlip)

            void answer(const Response &response) {
                if (!used.exchange(true)) postbox->post(address, response);
            }

        private:
            const std::shared_ptr<Postbox> postbox;
            const Address address;
            std::atomic_bool used = false;
        };
    }

    Postbox::Postbox(QObject *receiver, std::function<void(const Address &, const Response &)> deliver)
        : receiver(receiver), deliver(std::move(deliver)) {}

    Responder Postbox::responderFor(const std::shared_ptr<Postbox> &postbox, const Address &address) {
        return [slip = std::make_shared<ReplySlip>(postbox, address)](const Response &response) { slip->answer(response); };
    }

    void Postbox::post(const Address &address, const Response &response) {
        // Held until the event is queued, or the receiver could go away in between.
        const QMutexLocker lock(&mutex);
        if (receiver == nullptr) return;
        QMetaObject::invokeMethod(receiver, [deliver = deliver, address, response] { deliver(address, response); }, Qt::QueuedConnection);
    }

    void Postbox::close() {
        const QMutexLocker lock(&mutex);
        receiver = nullptr;
    }
}
