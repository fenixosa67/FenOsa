// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterTestJobs.hpp"

#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterFeeds.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/api/remote/RouterViews.hpp"
#include "include/base/Threads.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineControl.h"

#include <QDateTime>
#include <QJsonArray>

#include <algorithm>
#include <utility>

namespace RemoteApi {
    namespace {
        constexpr qsizetype keptTestJobs = 32;
        constexpr int cancelWaitMs = 10000;

        Response noSuchTest(int id) { return Answers::notFound(QStringLiteral("Unknown test %1").arg(id)); }
    }

    TestJobs::TestJobs(Engine::EngineControl &engine, QObject *owner, Feeds &feeds) : engine(engine), owner(owner), feeds(feeds) {}

    TestJobs::JobPtr TestJobs::find(int id) const {
        const auto found = std::find_if(jobs.begin(), jobs.end(), [id](const JobPtr &job) { return job->id == id; });
        return found == jobs.end() ? nullptr : *found;
    }

    // ---- What clients see ----

    QJsonObject TestJobs::describe(const Job &job, bool withResults) const {
        const auto stateName = [&job] {
            switch (job.state) {
                case Job::State::Running:
                    return QStringLiteral("running");
                case Job::State::Cancelled:
                    return QStringLiteral("cancelled");
                case Job::State::Done:
                    break;
            }
            return QStringLiteral("done");
        };
        QJsonArray ids;
        for (const int id : job.profileIds) ids << id;
        QJsonObject json{
            {"id", job.id},
            {"kind", job.kind},
            {"state", stateName()},
            {"profile_ids", ids},
            {"started_at", job.startedAt},
            {"finished_at", job.finishedAt},
        };
        if (!withResults || job.state == Job::State::Running) return json;
        QJsonArray results;
        for (const auto &profile : Configs::dataManager->profilesRepo->GetProfileBatch(job.profileIds)) results << Views::profile(engine, profile);
        json["results"] = results;
        return json;
    }

    Response TestJobs::progressOf(const Job &job) const {
        return Response::Ok(describe(job, true), job.state == Job::State::Running ? 202 : 200);
    }

    Response TestJobs::list() const {
        QJsonArray all;
        for (const auto &job : jobs) all << describe(*job, false);
        return Response::Ok(QJsonObject{{"jobs", all}});
    }

    Response TestJobs::show(int id) const {
        const auto job = find(id);
        return job == nullptr ? noSuchTest(id) : Response::Ok(describe(*job, true));
    }

    // ---- From start to end ----

    std::optional<Response> TestJobs::start(Engine::TestKind kind, const QString &kindName, const QList<int> &profileIds, const Patience &patience,
                                            const Responder &respond) {
        const auto occupied = Answers::busy(QStringLiteral("A test is already running"));
        if (engine.testsRunning()) return occupied;
        const auto job = std::make_shared<Job>();
        job->id = ++lastId;
        job->kind = kindName;
        job->profileIds = profileIds;
        job->startedAt = QDateTime::currentSecsSinceEpoch();
        // The end comes on a thread of the test, or at once when it is refused after all. Whether it was stopped is known only there.
        const auto ended = [this, id = job->id] {
            QMetaObject::invokeMethod(owner, [this, id, stopped = engine.testsStopRequested()] { finish(id, stopped); }, Qt::QueuedConnection);
        };
        if (!engine.runTests(kind, profileIds, ended)) return occupied;

        jobs.prepend(job);
        if (jobs.size() > keptTestJobs) jobs.resize(keptTestJobs);
        feeds.changed(Engine::ChangeTopic::Tests);
        if (!patience.wait) return Response::Ok(describe(*job, false), 202);
        job->pending << Pending::start(owner, respond, patience.timeoutMs, [this, job] { return progressOf(*job); });
        return std::nullopt;
    }

    void TestJobs::finish(int id, bool stopped) {
        const auto job = find(id);
        if (job == nullptr || job->state != Job::State::Running) return;
        job->state = stopped || job->cancelRequested ? Job::State::Cancelled : Job::State::Done;
        job->finishedAt = QDateTime::currentSecsSinceEpoch();
        feeds.changed(Engine::ChangeTopic::Tests | Engine::ChangeTopic::Profiles);
        const auto answer = progressOf(*job);
        for (const auto &pending : std::exchange(job->pending, {})) pending->answer(answer);
    }

    std::optional<Response> TestJobs::cancel(int id, const Responder &respond) {
        const auto job = find(id);
        if (job == nullptr) return noSuchTest(id);
        if (job->state != Job::State::Running) return progressOf(*job);
        job->cancelRequested = true;
        job->pending << Pending::start(owner, respond, cancelWaitMs, [this, job] { return progressOf(*job); });
        runOnNewThread([&engine = engine] { engine.stopTests(); }); // it waits for the core
        return std::nullopt;
    }
}
