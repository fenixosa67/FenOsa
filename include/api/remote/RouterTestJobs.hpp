// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/RouterPending.hpp"
#include "include/engine/EngineTypes.h"

#include <QJsonObject>
#include <QList>
#include <QString>

#include <memory>
#include <optional>

namespace Engine {
    class EngineControl;
}

namespace RemoteApi {
    class Feeds;
    struct Patience;

    // The tests that clients have started, the last ones first. Main thread.
    class TestJobs {
    public:
        TestJobs(Engine::EngineControl &engine, QObject *owner, Feeds &feeds);

        // An answer at once, or nothing for a client that waits for the end.
        std::optional<Response> start(Engine::TestKind kind, const QString &kindName, const QList<int> &profileIds, const Patience &patience,
                                      const Responder &respond);
        std::optional<Response> cancel(int id, const Responder &respond);
        [[nodiscard]] Response list() const;
        [[nodiscard]] Response show(int id) const;

    private:
        struct Job {
            enum class State { Running, Done, Cancelled };
            int id = 0;
            QString kind;
            QList<int> profileIds;
            State state = State::Running;
            qint64 startedAt = 0;
            qint64 finishedAt = 0;
            bool cancelRequested = false;
            QList<PendingPtr> pending;
        };
        using JobPtr = std::shared_ptr<Job>;

        [[nodiscard]] JobPtr find(int id) const;
        [[nodiscard]] QJsonObject describe(const Job &job, bool withResults) const;
        [[nodiscard]] Response progressOf(const Job &job) const; // 202 while it runs
        void finish(int id, bool stopped);

        Engine::EngineControl &engine;
        QObject *owner;
        Feeds &feeds;
        QList<JobPtr> jobs;
        int lastId = 0;
    };
}
