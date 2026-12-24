// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineControl.h"

#include <algorithm>
#include <iterator>

// The endpoints that test profiles and forget results.
namespace RemoteApi {
    namespace {
        constexpr int testWaitSeconds = 300;

        struct TestKindName {
            const char *name;
            Engine::TestKind kind;
        };

        constexpr TestKindName testKinds[] = {
            {"latency", Engine::TestKind::Latency},
            {"ip", Engine::TestKind::Ip},
            {"speed", Engine::TestKind::Speed},
        };
    }

    namespace Handlers {
        std::optional<Response> postTest(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Required);
            const auto name = body.text(QStringLiteral("kind")).value_or(QString());
            if (body.failed()) return body.error();
            const auto *kind = std::find_if(std::begin(testKinds), std::end(testKinds),
                                            [&name](const auto &known) { return name == QLatin1String(known.name); });
            if (kind == std::end(testKinds)) return Answers::badRequest(QStringLiteral("\"kind\" must be latency, ip or speed"));

            auto ids = readSelection(body);
            const auto patience = body.patience(false, testWaitSeconds);
            if (body.failed()) return body.error();
            // Those that choose a server themselves have nothing of their own to test.
            const auto selectors = Configs::dataManager->profilesRepo->GetProfileIdsByType(QStringLiteral("autoselector"));
            ids.removeIf([&selectors](int id) { return selectors.contains(id); });
            if (ids.isEmpty()) return Answers::noProfiles();
            return desk.tests.start(kind->kind, name, ids, patience, call.respond);
        }

        std::optional<Response> getTests(Desk &desk, const Call &) { return desk.tests.list(); }

        std::optional<Response> getTest(Desk &desk, const Call &call) { return desk.tests.show(call.id); }

        std::optional<Response> deleteTest(Desk &desk, const Call &call) { return desk.tests.cancel(call.id, call.respond); }

        std::optional<Response> deleteResults(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Required);
            const auto ids = readSelection(body);
            if (body.failed()) return body.error();
            if (ids.isEmpty()) return Answers::noProfiles();
            return Response::Ok(QJsonObject{{"cleared", desk.engine.clearTestResults(ids)}});
        }

        std::optional<Response> getEvents(Desk &desk, const Call &call) { return desk.feeds.events(call.request, call.respond); }

        std::optional<Response> getLogs(Desk &desk, const Call &call) { return desk.feeds.logs(call.request, call.respond); }
    }
}
