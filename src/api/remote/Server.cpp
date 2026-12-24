// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/Server.hpp"

#include "include/api/remote/Listener.hpp"

#include <QCoreApplication>
#include <QMutexLocker>
#include <QThread>

namespace RemoteApi {
    Server *Server::instance() {
        static auto *const server = new Server;
        return server;
    }

    Server::Server() : QObject(QCoreApplication::instance()) {
        published.text = tr("Off");
        if (auto *app = QCoreApplication::instance(); app != nullptr) connect(app, &QCoreApplication::aboutToQuit, this, &Server::shutdown);
    }

    Server::~Server() { shutdown(); }

    void Server::setDispatcher(Dispatcher dispatcher) { this->dispatcher = std::move(dispatcher); }

    // ---- The listener's thread ----

    bool Server::wakeListener(const Config &config) {
        if (ended) return false;
        if (listener != nullptr) return true;
        if (!config.enabled) {
            ApplyResult off;
            off.port = config.port;
            off.text = tr("Off");
            publish(off);
            return false;
        }
        const auto toMainThread = [this](const Request &request, const Responder &respond) {
            QMetaObject::invokeMethod(this, [this, request, respond] { dispatch(request, respond); }, Qt::QueuedConnection);
        };
        thread = new QThread(this);
        thread->setObjectName(QStringLiteral("RemoteApi"));
        listener = new Listener({.publish = [this](const ApplyResult &result) { publish(result); }, .request = toMainThread});
        listener->moveToThread(thread);
        // The thread still does this while it ends, so the sockets go away where they have lived.
        connect(thread, &QThread::finished, listener, &QObject::deleteLater);
        thread->start();
        return true;
    }

    void Server::apply(const Config &config) {
        if (!wakeListener(config)) return;
        QMetaObject::invokeMethod(listener, [listener = listener, config] { listener->apply(config); }, Qt::QueuedConnection);
    }

    ApplyResult Server::applyAndWait(const Config &config) {
        if (!wakeListener(config)) return lastResult();
        // After what was asked for before. The listener never waits for this thread, so this cannot hang.
        ApplyResult result;
        const auto work = [this, &config, &result] { result = listener->apply(config); };
        QMetaObject::invokeMethod(listener, work, Qt::BlockingQueuedConnection);
        return result;
    }

    void Server::shutdown() {
        if (ended) return;
        ended = true;
        if (thread != nullptr) {
            // Queued like the answers, so those given before are written first.
            if (thread->isRunning()) QMetaObject::invokeMethod(listener, [this] { listener->finish(); }, Qt::BlockingQueuedConnection);
            thread->quit();
            thread->wait();
            listener = nullptr;
        }
        ApplyResult off;
        off.text = tr("Off");
        publish(off);
    }

    void Server::dispatch(const Request &request, const Responder &respond) {
        if (ended || !dispatcher) {
            respond(Response::Error(503, QStringLiteral("exiting"), tr("FenOsa is shutting down")));
            return;
        }
        dispatcher(request, respond);
    }

    // ---- The outcome ----

    void Server::publish(const ApplyResult &result) {
        {
            const QMutexLocker lock(&mutex);
            const bool sameText = published.text == result.text;
            published = result;
            if (sameText) return;
        }
        QMetaObject::invokeMethod(this, [this, text = result.text] { emit statusChanged(text); }, Qt::QueuedConnection);
    }

    ApplyResult Server::lastResult() const {
        const QMutexLocker lock(&mutex);
        return published;
    }

    QString Server::statusText() const { return lastResult().text; }
}
