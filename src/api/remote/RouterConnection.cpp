// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/Router.hpp"
#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/api/remote/RouterViews.hpp"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/EngineControl.h"

#include <QDateTime>

// The endpoints that connect and disconnect.
namespace RemoteApi {
    namespace {
        constexpr int connectionWaitSeconds = 30;
        constexpr qint64 usualResultAge = 3600; // seconds that a test result counts

        // A choice between profiles by their latency.
        struct Race {
            QList<int> candidates;
            qint64 startedAt = 0;
            qint64 maxAge = 0;
            bool restart = false;

            // One that came since the request counts for any max_age.
            [[nodiscard]] bool hasResult(const Configs::Profile &profile) const {
                if (profile.latency_at <= 0 || !profile.HasLatencyResult()) return false;
                return profile.latency_at >= startedAt || startedAt - profile.latency_at < maxAge;
            }
        };

        std::shared_ptr<Configs::Profile> fastestOf(const Race &race) {
            std::shared_ptr<Configs::Profile> best;
            for (const auto &profile : Configs::dataManager->profilesRepo->GetProfileBatch(race.candidates)) {
                const bool works = profile->latency > 0 && race.hasResult(*profile);
                if (works && (best == nullptr || profile->latency < best->latency)) best = profile;
            }
            return best;
        }

        void startFastest(Desk &desk, const Race &race, const PendingPtr &pending) {
            const auto best = fastestOf(race);
            if (best == nullptr) {
                const auto message = QStringLiteral("No candidate passed the latency test");
                answerOrLog(pending, Response::Error(409, QStringLiteral("no_working_profile"), message));
                return;
            }
            LogForUser(Router::tr("[API] Lowest latency: %1 (%2 ms)").arg(Views::nameOf(*best)).arg(best->latency));
            if (const auto now = desk.connector.launch(best->id, race.restart, pending)) answerOrLog(pending, *now);
        }

        std::optional<Response> connectFastest(Desk &desk, BodyReader &body, bool restart, const Patience &patience, const Responder &respond) {
            const auto chosenGroup = body.id(QStringLiteral("group"));
            const auto filter = body.nameFilter(QStringLiteral("name"));
            const auto maxAge = body.integer(QStringLiteral("max_age")).value_or(usualResultAge);
            if (body.failed()) return body.error();
            if (maxAge < 0) return Answers::badRequest(QStringLiteral("\"max_age\" must not be negative"));

            const int groupId = chosenGroup.value_or(Configs::dataManager->settingsRepo->current_group);
            const auto group = Configs::dataManager->groupsRepo->GetGroup(groupId);
            if (group == nullptr) return Answers::notFound(QStringLiteral("Unknown group %1").arg(groupId));
            if (group->archive) return Response::Error(409, QStringLiteral("group_archived"), QStringLiteral("The group is archived"));

            Race race{.startedAt = QDateTime::currentSecsSinceEpoch(), .maxAge = maxAge, .restart = restart};
            QList<int> untested;
            for (const auto &profile : Views::profilesNamed(filter, Views::shownProfiles(*group))) {
                if (profile->type == QLatin1String("autoselector")) continue; // it has a latency of its own servers
                race.candidates << profile->id;
                if (!race.hasResult(*profile)) untested << profile->id;
            }
            if (race.candidates.isEmpty()) return Answers::noProfiles();
            if (desk.connector.isBusy()) return Answers::connectionBusy();

            const auto pending = desk.connector.waitFor(patience, respond);
            const auto finish = [&desk, race, pending] { startFastest(desk, race, pending); };
            if (untested.isEmpty()) {
                finish();
            } else {
                LogForUser(Router::tr("[API] Testing %n profile(s) to find the lowest latency", nullptr, static_cast<int>(untested.size())));
                // The tests end on a thread of their own.
                desk.engine.queueUrlTests(untested, [owner = desk.owner, finish] { QMetaObject::invokeMethod(owner, finish, Qt::QueuedConnection); });
            }
            return pending == nullptr ? std::optional(desk.connector.accepted()) : std::nullopt;
        }

        // The profile that the client named, or why there is none.
        std::optional<Response> readProfileToConnect(Desk &desk, const std::optional<int> &named, const QString &select, int &id) {
            if (named) {
                id = *named;
                const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
                if (profile == nullptr) return Answers::notFound(QStringLiteral("Unknown profile %1").arg(id));
                return std::nullopt;
            }
            if (select != QLatin1String("last")) return Answers::badRequest(QStringLiteral("Unknown \"select\": %1").arg(select));
            id = desk.engine.resolveLastProfile();
            if (id < 0) return Answers::notFound(QStringLiteral("FenOsa has no profile to resume"));
            return std::nullopt;
        }
    }

    namespace Handlers {
        std::optional<Response> putConnection(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Required);
            const auto named = body.id(QStringLiteral("profile"));
            const auto select = body.text(QStringLiteral("select"));
            const bool restart = body.boolean(QStringLiteral("restart")).value_or(false);
            const auto patience = body.patience(true, connectionWaitSeconds);
            if (body.failed()) return body.error();
            if (named.has_value() == select.has_value()) {
                return Answers::badRequest(QStringLiteral("Name the profile with either \"profile\" or \"select\""));
            }
            if (select == QLatin1String("lowest_latency")) return connectFastest(desk, body, restart, patience, call.respond);

            int id = -1;
            if (const auto wrong = readProfileToConnect(desk, named, select.value_or(QString()), id)) return wrong;
            const auto pending = desk.connector.waitFor(patience, call.respond);
            const auto now = desk.connector.launch(id, restart, pending);
            if (pending == nullptr) return now ? now : std::optional(desk.connector.accepted());
            if (now) pending->answer(*now);
            return std::nullopt;
        }

        std::optional<Response> deleteConnection(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Optional);
            const auto patience = body.patience(true, connectionWaitSeconds);
            if (body.failed()) return body.error();
            return desk.connector.stop(patience, call.respond);
        }
    }
}
