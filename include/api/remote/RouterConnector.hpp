// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/RouterPending.hpp"

#include <QHash>
#include <QList>

#include <functional>
#include <optional>

namespace Engine {
    class EngineControl;
}

namespace RemoteApi {
    struct Patience;

    // Starts, restarts and stops profiles for requests, and tells them how that went. Nothing here ever opens a dialog.
    //
    // Functions that return an optional answer have an answer already when there is one. Otherwise the pending request gets it.
    class Connector {
    public:
        Connector(Engine::EngineControl &engine, QObject *owner);

        [[nodiscard]] bool isBusy() const; // a start or a stop is under way
        [[nodiscard]] Response done() const;     // 200 and the status
        [[nodiscard]] Response accepted() const; // 202 and the status: it goes on without the client

        // Null for a client that does not wait. When its time is up it is told that the work goes on.
        PendingPtr waitFor(const Patience &patience, const Responder &respond) const;

        // Without `restart`, a profile that runs already is left alone.
        std::optional<Response> launch(int profileId, bool restart, const PendingPtr &pending);

        // `change` gets the number that a start caused by it must have, and returns whether there was one.
        std::optional<Response> change(const Patience &patience, const Responder &respond, const std::function<bool(quint64 serial)> &change);

        std::optional<Response> stop(const Patience &patience, const Responder &respond);

        // Does `work` when no profile runs any more: at once when none has to be stopped. It is done even when the request that asked
        // for it has been answered by then. Returns the error when a start or a stop is under way.
        std::optional<Response> afterStop(bool stopRunning, const std::function<void()> &work);

    private:
        using Outcome = std::function<void(const std::optional<Response> &failure)>;

        void requestStop();
        void started(const PendingPtr &pending, const std::optional<Response> &failure);

        Engine::EngineControl &engine;
        QObject *owner;
        QHash<quint64, Outcome> starts; // by the number of the start
        QList<std::function<void()>> stops;
        QList<PendingPtr> settling; // started, but the engine still says "connecting"
    };
}
