// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterOutcomes.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/api/remote/RouterViews.hpp"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineControl.h"
#include "include/engine/services/ImportService.h"
#include "include/engine/services/ProfileService.h"
#include "include/subscription/Outcome.h"

#include <QJsonArray>

// The endpoints that import, delete and edit profiles.
namespace RemoteApi {
    namespace {
        constexpr int importWaitSeconds = 60;
        constexpr int profilesDeleteWaitSeconds = 30;

        using Engine::ImportService::Source;
    }

    namespace Handlers {
        std::optional<Response> postImport(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Required);
            const auto kind = body.text(QStringLiteral("as")).value_or(QString());
            const auto text = body.text(QStringLiteral("text")).value_or(QString());
            const auto url = body.text(QStringLiteral("url")).value_or(QString()).trimmed();
            const auto groupId = std::make_shared<int>(body.id(QStringLiteral("group")).value_or(-1));
            const auto patience = body.patience(true, importWaitSeconds);
            if (body.failed()) return body.error();

            const bool isText = kind == QLatin1String("profiles");
            if (!isText && kind != QLatin1String("url")) return Answers::badRequest(QStringLiteral("\"as\" must be profiles or url"));
            if (isText && text.trimmed().isEmpty()) return Answers::badRequest(QStringLiteral("\"text\" is required and must not be empty"));
            if (!isText && !Outcomes::isWebAddress(url)) return Answers::badRequest(QStringLiteral("\"url\" must be an http or https URL"));

            const auto pending = Pending::start(desk.owner, call.respond, patience.limitMs(), [groupId] {
                return Response::Ok(QJsonObject{{"group", *groupId}, {"state", QStringLiteral("queued")}}, 202);
            });
            // The service itself writes the outcome to the log, also when nobody waits for it here.
            const auto imported = [&desk, pending](const Subscription::UpdateOutcome &outcome) {
                desk.feeds.changed(Engine::ChangeTopic::Groups | Engine::ChangeTopic::Profiles);
                pending->answer(Outcomes::ofImport(outcome));
            };
            const Engine::ImportService::Request wanted{
                .source = isText ? Source::Text : Source::Url,
                .payload = isText ? text : url,
                .groupId = *groupId,
            };
            const auto refused = Engine::ImportService::Import(wanted, desk.whileHere(imported), groupId.get());
            if (refused) pending->answer(Answers::ofService(*refused));
            return std::nullopt;
        }

        std::optional<Response> deleteProfiles(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Required);
            const auto ids = readSelection(body);
            const auto patience = body.patience(true, profilesDeleteWaitSeconds);
            if (body.failed()) return body.error();
            if (ids.isEmpty()) return Answers::noProfiles();

            const auto isRunning = [&engine = desk.engine, ids] {
                const auto running = engine.runningSnapshot();
                return running != nullptr && ids.contains(running->id);
            };
            const auto pending = Pending::start(desk.owner, call.respond, patience.limitMs(), [count = ids.size()] {
                return Response::Ok(QJsonObject{{"deleted", count}, {"state", QStringLiteral("stopping")}}, 202);
            });
            const auto busy = desk.connector.afterStop(isRunning(), [&desk, ids, isRunning, pending] {
                if (isRunning()) { // started anew while the other was stopping
                    answerOrLog(pending, Answers::busy(QStringLiteral("One of the profiles is running")));
                    return;
                }
                int deleted = 0;
                const auto refused = Engine::ProfileService::Delete(ids, &deleted);
                if (deleted > 0) desk.feeds.changed(Engine::ChangeTopic::Groups | Engine::ChangeTopic::Profiles); // maybe not all of them
                answerOrLog(pending, refused ? Answers::ofService(*refused) : Response::Ok(QJsonObject{{"deleted", deleted}}));
            });
            if (busy) pending->answer(*busy);
            return std::nullopt;
        }

        // ---- The configuration of one ----

        std::optional<Response> getProfileConfig(Desk &, const Call &call) {
            const auto config = Engine::ProfileService::ReadConfig(call.id);
            if (!config) return Answers::notFound(QStringLiteral("Unknown profile %1").arg(call.id));
            return Response::Ok(QJsonObject{
                {"id", call.id},
                {"type", config->type},
                {"name", config->name},
                {"outbound", config->outbound},
                {"link", config->link},
                {"editable", config->notEditable.isEmpty()},
                {"reason", config->notEditable},
            });
        }

        std::optional<Response> putProfileConfig(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Required);
            Engine::ProfileService::ConfigInput input;
            input.link = body.text(QStringLiteral("link"));
            if (body.failed()) return body.error();
            if (body.has(QStringLiteral("outbound")) == input.link.has_value()) {
                return Answers::badRequest(QStringLiteral("Send exactly one of \"outbound\" and \"link\""));
            }
            if (!input.link) {
                const auto outbound = body.raw(QStringLiteral("outbound"));
                if (!outbound.isObject()) return Answers::badRequest(QStringLiteral("\"outbound\" must be an object"));
                input.outbound = outbound.toObject();
            }

            const int id = call.id;
            if (const auto refused = Engine::ProfileService::CheckConfigEdit(id)) return Answers::ofService(*refused);
            // A start and a test read the profiles on other threads.
            if (desk.connector.isBusy()) return Answers::connectionBusy();
            if (desk.engine.testsRunning()) return Answers::busy(QStringLiteral("A test is running"));
            Engine::ProfileService::ConfigApplied applied;
            if (const auto refused = Engine::ProfileService::ApplyConfig(id, input, &applied)) return Answers::ofService(*refused);
            desk.feeds.changed(Engine::ChangeTopic::Profiles);
            const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
            if (profile == nullptr) return Answers::notFound(QStringLiteral("Profile %1 was deleted meanwhile").arg(id));
            return Response::Ok(QJsonObject{
                {"profile", Views::profile(desk.engine, profile)},
                {"warnings", QJsonArray::fromStringList(applied.warnings)},
                {"restart_needed", desk.engine.restartPending()},
            });
        }
    }
}
