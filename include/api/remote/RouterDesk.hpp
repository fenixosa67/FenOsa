// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/RouterConnector.hpp"
#include "include/api/remote/RouterFeeds.hpp"
#include "include/api/remote/RouterTestJobs.hpp"
#include "include/api/remote/RouterTransfers.hpp"

#include <QPointer>

#include <utility>

namespace RemoteApi {
    // What the endpoints work with, and what they remember from one request to the next. Main thread.
    struct Desk {
        Desk(Engine::EngineControl &engine, QObject *owner)
            : engine(engine), owner(owner), connector(engine, owner), feeds(engine, owner), tests(engine, owner, feeds), transfers(owner) {}

        Engine::EngineControl &engine;
        QObject *owner; // of timers, and the receiver of calls from other threads
        Connector connector;
        Feeds feeds;
        TestJobs tests;
        Transfers transfers;
        // The database has been replaced: what is in memory is old, so nothing but the restart may happen any more.
        bool restarting = false;

        // `work` for a service that calls back later: it is not done when the API has gone by then.
        template<typename Work>
        [[nodiscard]] auto whileHere(Work work) const {
            return [here = QPointer(owner), work = std::move(work)](const auto &...results) {
                if (here != nullptr) work(results...);
            };
        }
    };
}
