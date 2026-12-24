// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterConnector.hpp"

#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/api/remote/RouterViews.hpp"
#include "include/database/entities/Profile.h"
#include "include/engine/EngineControl.h"

#include <utility>

namespace RemoteApi {
    using Engine::ConnectionState;
    using Engine::EngineControl;

    Connector::Connector(EngineControl &engine, QObject *owner) : engine(engine), owner(owner) {
        QObject::connect(&engine, &EngineControl::startFinished, owner,
                         [this](quint64 serial, int, Engine::StartOutcome outcome, const QString &error) {
                             const auto report = starts.take(serial);
                             if (!report) return;
                             const bool good = outcome == Engine::StartOutcome::Started;
                             report(good ? std::nullopt : std::optional(Answers::ofStart(outcome, error)));
                         });
        QObject::connect(&engine, &EngineControl::stopFinished, owner, [this] {
            for (const auto &work : std::exchange(stops, {})) work();
        });
        QObject::connect(&engine, &EngineControl::connectionStateChanged, owner, [this](ConnectionState state) {
            if (state == ConnectionState::Connecting) return;
            for (const auto &pending : std::exchange(settling, {})) pending->answer(done());
        });
    }

    bool Connector::isBusy() const {
        const auto state = engine.connectionState();
        return state == ConnectionState::Connecting || state == ConnectionState::Stopping;
    }

    Response Connector::done() const { return Response::Ok(Views::status(engine)); }

    Response Connector::accepted() const { return Response::Ok(Views::status(engine), 202); }

    PendingPtr Connector::waitFor(const Patience &patience, const Responder &respond) const {
        if (!patience.wait) return nullptr;
        return Pending::start(owner, respond, patience.timeoutMs, [this] { return accepted(); });
    }

    // ---- Starting ----

    void Connector::started(const PendingPtr &pending, const std::optional<Response> &failure) {
        if (!pending->isOpen()) return;
        if (failure) pending->answer(*failure);
        else if (engine.connectionState() == ConnectionState::Connecting) settling << pending; // the status is not final yet
        else pending->answer(done());
    }

    std::optional<Response> Connector::launch(int profileId, bool restart, const PendingPtr &pending) {
        if (isBusy()) return Answers::connectionBusy();
        const auto running = engine.runningSnapshot();
        if (!restart && running != nullptr && running->id == profileId) return done();
        const auto serial = engine.nextStartSerial();
        if (pending != nullptr) starts.insert(serial, [this, pending](const auto &failure) { started(pending, failure); });
        engine.start({.profileId = profileId, .interactive = false, .serial = serial});
        return std::nullopt;
    }

    std::optional<Response> Connector::change(const Patience &patience, const Responder &respond, const std::function<bool(quint64)> &change) {
        const auto serial = engine.nextStartSerial();
        const auto pending = waitFor(patience, respond);
        // Before the change: a start that fails at once tells so from inside it.
        if (pending != nullptr) starts.insert(serial, [this, pending](const auto &failure) { started(pending, failure); });
        const bool restarted = change(serial);
        if (pending == nullptr) return accepted();
        if (!restarted) {
            starts.remove(serial);
            pending->answer(done());
        }
        return std::nullopt;
    }

    // ---- Stopping ----

    void Connector::requestStop() { engine.stop({.manual = true, .interactive = false}); }

    std::optional<Response> Connector::stop(const Patience &patience, const Responder &respond) {
        if (isBusy()) return Answers::connectionBusy();
        if (engine.connectionState() == ConnectionState::Idle) {
            requestStop(); // a profile that has crashed may be waiting for the core to come back
            return done();
        }
        const auto pending = waitFor(patience, respond);
        if (pending != nullptr) stops << [this, pending] { pending->answer(done()); };
        requestStop();
        return pending == nullptr ? std::optional(accepted()) : std::nullopt;
    }

    std::optional<Response> Connector::afterStop(bool stopRunning, const std::function<void()> &work) {
        if (isBusy()) return Answers::connectionBusy();
        if (stopRunning && engine.runningSnapshot() != nullptr) {
            stops << work;
            requestStop();
        } else {
            work();
        }
        return std::nullopt;
    }
}
