// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterOutcomes.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/api/remote/RouterViews.hpp"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/entities/Profile.h"
#include "include/engine/EngineControl.h"
#include "include/engine/services/GroupService.h"
#include "include/subscription/Outcome.h"

#include <QJsonArray>

// The endpoints that add, update and delete groups.
namespace RemoteApi {
    namespace {
        constexpr int groupUpdateWaitSeconds = 60;
        constexpr int allGroupsWaitSeconds = 120;
        constexpr int groupDeleteWaitSeconds = 30;

        // As it is now: an update changes it while the client waits.
        QJsonObject withGroup(int id, QJsonObject answer = {}) {
            const auto group = Configs::dataManager->groupsRepo->GetGroup(id);
            answer["group"] = group == nullptr ? QJsonValue() : Views::group(*group);
            return answer;
        }

        // With `mayFail` the update is only a part of what the client asked for, so its failure is told in a good answer.
        void updateGroup(const Desk &desk, int id, bool mayFail, int limitMs, const Responder &respond) {
            const auto pending = Pending::start(desk.owner, respond, limitMs, [id] { return Response::Ok(withGroup(id), 202); });
            const auto updated = [id, mayFail, pending](const Subscription::UpdateOutcome &outcome) {
                if (outcome.ok() || mayFail) pending->answer(Response::Ok(withGroup(id, {{"update", Outcomes::ofUpdate(outcome)}})));
                else pending->answer(Outcomes::failed(outcome, Outcomes::whyFailed(outcome)));
            };
            const auto refused = Engine::GroupService::Update(id, desk.whileHere(updated));
            if (!refused) return;
            const QJsonObject failure{{"ok", false}, {"error", refused->message}};
            pending->answer(mayFail ? Response::Ok(withGroup(id, {{"update", failure}})) : Answers::ofService(*refused));
        }
    }

    namespace Handlers {
        std::optional<Response> postGroup(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Required);
            const auto name = body.text(QStringLiteral("name"));
            const auto url = body.text(QStringLiteral("url"));
            const auto autoUpdate = body.boolean(QStringLiteral("auto_update"));
            const bool updateNow = body.boolean(QStringLiteral("update")).value_or(true);
            const auto routeId = body.id(QStringLiteral("route_id"));
            const auto importRoute = body.boolean(QStringLiteral("import_route"));
            const auto patience = body.patience(true, groupUpdateWaitSeconds);
            if (body.failed()) return body.error();

            const Engine::GroupService::NewGroup wanted{
                .name = name.value_or(QString()).trimmed(),
                .url = url.value_or(QString()).trimmed(),
                .autoUpdate = autoUpdate.value_or(true),
                .routeId = routeId.value_or(-1),
                .importRoute = importRoute.value_or(false),
            };
            if (wanted.name.isEmpty()) return Answers::badRequest(QStringLiteral("\"name\" is required and must not be empty"));
            if (url && !Outcomes::isWebAddress(wanted.url)) return Answers::badRequest(QStringLiteral("\"url\" must be an http or https URL"));
            if (wanted.routeId < -1) return Answers::badRequest(QStringLiteral("\"route_id\" must be -1 or a routing profile id"));

            int id = -1;
            if (const auto refused = Engine::GroupService::Add(wanted, &id)) return Answers::ofService(*refused);
            desk.feeds.changed(Engine::ChangeTopic::Groups | Engine::ChangeTopic::Profiles);
            if (wanted.url.isEmpty() || !updateNow) return Response::Ok(withGroup(id, {{"update", QJsonValue()}}));
            updateGroup(desk, id, true, patience.limitMs(), call.respond);
            return std::nullopt;
        }

        std::optional<Response> postGroupUpdate(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Optional);
            const auto patience = body.patience(true, groupUpdateWaitSeconds);
            if (body.failed()) return body.error();
            updateGroup(desk, call.id, false, patience.limitMs(), call.respond);
            return std::nullopt;
        }

        std::optional<Response> postGroupsUpdate(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Optional);
            const auto patience = body.patience(true, allGroupsWaitSeconds);
            if (body.failed()) return body.error();
            const auto queued = std::make_shared<QJsonArray>();
            const auto pending = Pending::start(desk.owner, call.respond, patience.limitMs(),
                                                [queued] { return Response::Ok(QJsonObject{{"queued", *queued}}, 202); });
            const auto updated = [pending](const QList<Subscription::UpdateOutcome> &outcomes) {
                QJsonArray results;
                for (const auto &outcome : outcomes) {
                    auto result = Outcomes::ofUpdate(outcome);
                    result["id"] = outcome.gid;
                    results << result;
                }
                pending->answer(Response::Ok(QJsonObject{{"results", results}}));
            };
            for (const int id : Engine::GroupService::UpdateAll(desk.whileHere(updated))) *queued << id;
            if (queued->isEmpty()) pending->answer(Response::Ok(QJsonObject{{"results", QJsonArray()}}));
            return std::nullopt;
        }

        std::optional<Response> deleteGroup(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Optional);
            const auto patience = body.patience(true, groupDeleteWaitSeconds);
            if (body.failed()) return body.error();
            const int id = call.id;
            if (const auto refused = Engine::GroupService::CheckDelete(id)) return Answers::ofService(*refused);

            const auto isRunning = [&engine = desk.engine, id] {
                const auto running = engine.runningSnapshot();
                return running != nullptr && running->gid == id;
            };
            const auto pending = Pending::start(desk.owner, call.respond, patience.limitMs(), [id] {
                return Response::Ok(QJsonObject{{"deleted", id}, {"state", QStringLiteral("stopping")}}, 202);
            });
            const auto busy = desk.connector.afterStop(isRunning(), [&desk, id, isRunning, pending] {
                if (isRunning()) { // started anew while the other was stopping
                    answerOrLog(pending, Answers::busy(QStringLiteral("A profile of the group is running")));
                } else if (const auto refused = Engine::GroupService::Delete(id)) {
                    answerOrLog(pending, Answers::ofService(*refused));
                } else {
                    desk.feeds.changed(Engine::ChangeTopic::Groups | Engine::ChangeTopic::Profiles);
                    pending->answer(Response::Ok(QJsonObject{{"deleted", id}}));
                }
            });
            if (busy) pending->answer(*busy);
            return std::nullopt;
        }
    }
}
