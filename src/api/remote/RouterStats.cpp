// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterViews.hpp"
#include "include/configs/ExitThrough.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/TrafficStatsRepo.h"
#include "include/engine/EngineControl.h"
#include "include/stats/traffic/TrafficStatsManager.hpp"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>

#include <algorithm>

// The endpoints about traffic.
namespace RemoteApi {
    namespace {
        constexpr qint64 freshRatesMs = 3000;
        constexpr qint64 usualPeriod = 24 * 60 * 60; // seconds

        // False when there is something else than a number.
        bool readMoment(const Request &request, const QString &key, qint64 fallback, qint64 &moment) {
            bool isNumber = true;
            moment = request.query.contains(key) ? request.query.value(key).toLongLong(&isNumber) : fallback;
            return isNumber;
        }

        // Also for profiles that are gone and for what has no profile.
        QString usageName(int profileId, const QHash<int, QString> &knownNames) {
            if (profileId == Stats::DIRECT_STAT_PROFILE_ID) return QStringLiteral("Direct");
            if (const auto name = knownNames.value(profileId); !name.isEmpty()) return name;
            if (const auto profile = Configs::dataManager->profilesRepo->GetProfile(profileId)) return Views::nameOf(*profile);
            const auto exit = Configs::ExitOfProfileID(profileId);
            return exit == Configs::ExitThrough::Server ? QString() : QStringLiteral("%1 exit").arg(Configs::ExitName(exit));
        }

        template<typename Usage>
        void sortByTraffic(QList<Usage> &usage) {
            std::stable_sort(usage.begin(), usage.end(), [](const Usage &a, const Usage &b) { return a.up + a.down > b.up + b.down; });
        }

        QJsonArray usageOfApps(Configs::TrafficStatsRepo &repo, qint64 from, qint64 to) {
            auto usage = repo.QueryAppUsage(from, to);
            sortByTraffic(usage);
            QJsonArray items;
            for (const auto &app : usage) items << QJsonObject{{"name", app.process_name}, {"up", app.up}, {"down", app.down}};
            return items;
        }

        QJsonArray usageOfProfiles(Configs::TrafficStatsRepo &repo, qint64 from, qint64 to) {
            auto usage = repo.QueryConfigUsage(from, to);
            sortByTraffic(usage);
            QHash<int, QString> names;
            for (const auto &known : repo.GetAllConfigMeta()) names[known.profile_id] = known.name;
            QJsonArray items;
            for (const auto &item : usage) {
                items << QJsonObject{
                    {"id", item.profile_id},
                    {"name", usageName(item.profile_id, names)},
                    {"up", item.up},
                    {"down", item.down},
                };
            }
            return items;
        }
    }

    namespace Handlers {
        std::optional<Response> getLiveStats(Desk &desk, const Call &) {
            const auto rates = desk.engine.freshLiveRates(freshRatesMs).value_or(Engine::LiveRates{});
            return Response::Ok(QJsonObject{
                {"proxy", QJsonObject{{"up", rates.proxyUp}, {"down", rates.proxyDown}}},
                {"direct", QJsonObject{{"up", rates.directUp}, {"down", rates.directDown}}},
            });
        }

        std::optional<Response> getTrafficStats(Desk &, const Call &call) {
            const auto by = call.request.query.value(QStringLiteral("by"), QStringLiteral("profile"));
            const bool byApp = by == QLatin1String("app");
            if (!byApp && by != QLatin1String("profile")) return Answers::badRequest(QStringLiteral("\"by\" must be profile or app"));

            qint64 from = 0;
            qint64 to = 0;
            if (!readMoment(call.request, QStringLiteral("to"), QDateTime::currentSecsSinceEpoch(), to) ||
                !readMoment(call.request, QStringLiteral("from"), to - usualPeriod, from) || from > to) {
                return Answers::badRequest(QStringLiteral("\"from\" and \"to\" must be Unix seconds, \"from\" not after \"to\""));
            }
            auto *repo = Configs::dataManager->trafficStatsRepo.get();
            if (Configs::dataManager->settingsRepo->disable_traffic_aggregation || repo == nullptr || repo->Disabled()) {
                return Response::Error(409, QStringLiteral("stats_disabled"), QStringLiteral("Traffic statistics are turned off in FenOsa"));
            }
            Stats::trafficStatsManager->Flush(); // the last minute is not in the database yet
            return Response::Ok(QJsonObject{
                {"by", by},
                {"from", from},
                {"to", to},
                {"items", byApp ? usageOfApps(*repo, from, to) : usageOfProfiles(*repo, from, to)},
            });
        }
    }
}
