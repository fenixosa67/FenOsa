// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/database/DatabaseManager.h"
#include "include/engine/EngineControl.h"
#include "include/engine/services/ServiceTypes.h"
#include "include/engine/services/WarpService.h"

#include <QJsonArray>

// The endpoints about Cloudflare WARP.
namespace RemoteApi {
    namespace {
        namespace Warp = Engine::WarpService;

        constexpr int warpRegisterWaitMs = 90 * 1000;

        QJsonObject warpNow() {
            const auto now = Warp::Current();
            return {
                {"enabled", now.enabled},
                {"mode", now.mode},
                {"configured", now.configured},
                {"endpoint", now.endpoint},
                {"addresses", QJsonArray::fromStringList(now.addresses)},
                {"terms_accepted", now.termsAccepted},
                {"terms_url", QString::fromLatin1(Warp::kTermsUrl)},
                {"registering", now.registering},
            };
        }

        Response warpAnswer(const Desk &desk, int status = 200) {
            auto answer = warpNow();
            answer["restart_needed"] = desk.engine.restartPending();
            return Response::Ok(answer, status);
        }

        // A start and a test read the WARP settings on other threads, so they must not change under one.
        std::optional<Engine::ServiceError> refuseWhileBusy(const Desk &desk) {
            if (!desk.connector.isBusy()) return std::nullopt;
            const auto busy = Answers::connectionBusy();
            return Engine::ServiceError{busy.status, busy.errorCode, busy.errorMessage};
        }
    }

    namespace Handlers {
        std::optional<Response> getWarp(Desk &, const Call &) { return Response::Ok(warpNow()); }

        std::optional<Response> putWarp(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Required);
            Warp::Change change;
            change.enabled = body.boolean(QStringLiteral("enabled"));
            change.mode = body.text(QStringLiteral("mode"));
            if (body.failed()) return body.error();
            if (!change.enabled && !change.mode) return Answers::badRequest(QStringLiteral("Set \"enabled\", \"mode\" or both"));

            Warp::ChangeResult result;
            if (const auto refused = Warp::Apply(change, [&desk] { return refuseWhileBusy(desk); }, &result)) return Answers::ofService(*refused);
            if (result.changed) desk.feeds.changed(Engine::ChangeTopic::Settings | Engine::ChangeTopic::Status);
            return warpAnswer(desk);
        }

        std::optional<Response> postWarpRegister(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Optional);
            const auto mode = body.text(QStringLiteral("mode"));
            const bool termsAccepted = body.boolean(QStringLiteral("accept_terms")).value_or(false);
            if (body.failed()) return body.error();

            const auto pending = Pending::start(desk.owner, call.respond, warpRegisterWaitMs, [&desk] { return warpAnswer(desk, 202); });
            const auto mayStore = [&desk, here = QPointer(desk.owner)] { return here == nullptr ? std::nullopt : refuseWhileBusy(desk); };
            const auto registered = [&desk, pending](const Warp::RegisterResult &result) {
                if (result.error) {
                    desk.feeds.changed(Engine::ChangeTopic::Settings);
                    answerOrLog(pending, Answers::ofService(*result.error));
                    return;
                }
                if (result.restartNeeded) desk.engine.noteRestartNeeded(Engine::RestartReason::Routing);
                desk.feeds.changed(Engine::ChangeTopic::Settings | Engine::ChangeTopic::Status);
                pending->answer(warpAnswer(desk));
            };
            const auto wanted = mode.value_or(Configs::dataManager->settingsRepo->warp_mode);
            const auto refused = Warp::Register(wanted, termsAccepted, mayStore, desk.whileHere(registered));
            if (refused) pending->answer(Answers::ofService(*refused));
            else desk.feeds.changed(Engine::ChangeTopic::Settings); // "registering", and maybe "terms_accepted"
            return std::nullopt;
        }
    }
}
