// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/database/DatabaseManager.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/EngineControl.h"
#include "include/engine/services/StatsService.h"

#include <QJsonArray>
#include <QStringList>

// The endpoints for the connections that applications have through the running profile.
namespace RemoteApi {
    namespace {
        constexpr int closeWaitMs = 40000; // more than the core's own time limit

        Response nothingToClose() {
            return Response::Error(409, QStringLiteral("not_running"), QStringLiteral("No profile runs, so there is no connection to close"));
        }

        Response coreTrouble(const QString &message) { return Response::Error(503, QStringLiteral("core_unavailable"), message); }

        QJsonObject connectionRow(const Stats::ConnectionMetadata &row) {
            return {
                {"id", row.id},
                {"created_at", row.createdAtMs},
                {"closed_at", row.closedAtMs},
                {"network", row.network},
                {"protocol", row.protocol},
                {"source", row.source},
                {"source_name", row.sourceLocal ? QStringLiteral("Local") : row.sourceDisplay},
                {"destination", row.dest},
                {"domain", row.domain},
                {"process", row.process},
                {"process_path", row.processPath},
                {"outbound", row.outboundName},
                {"outbound_tag", row.outbound},
                {"rule", row.rule},
                {"rule_item", row.ruleItem},
                {"upload", row.upload},
                {"download", row.download},
                {"upload_speed", row.uploadSpeed},
                {"download_speed", row.downloadSpeed},
            };
        }

        // Nothing when it is not a list of names.
        std::optional<QStringList> readConnectionIds(const QJsonValue &value) {
            QStringList ids;
            for (const auto &item : value.toArray()) {
                if (item.toString().isEmpty()) return std::nullopt;
                ids << item.toString();
            }
            if (ids.isEmpty()) return std::nullopt;
            ids.removeDuplicates();
            return ids;
        }

        Response closeAnswer(const Engine::ConnectionCloseResult &result) {
            if (!result.rpcOK) return coreTrouble(QStringLiteral("FenOsa's core process is not reachable: %1").arg(result.error));
            if (result.error.trimmed() == QLatin1String("no instance is running")) return nothingToClose(); // the core's words
            if (!result.error.isEmpty()) return coreTrouble(result.error);
            return Response::Ok(QJsonObject{{"closed", result.closed}});
        }
    }

    namespace Handlers {
        std::optional<Response> getConnections(Desk &desk, const Call &) {
            desk.engine.watchConnections(); // also before a profile runs, so that the first list comes soon
            if (desk.engine.runningSnapshot() == nullptr) {
                return Response::Ok(QJsonObject{{"running", false}, {"updated_at", 0}, {"connections", QJsonArray()}});
            }
            if (!Configs::dataManager->settingsRepo->enable_stats) {
                return Response::Error(409, QStringLiteral("stats_disabled"), QStringLiteral("Statistics are turned off in FenOsa"));
            }
            const auto snapshot = desk.engine.connectionSnapshot();
            QJsonArray list;
            for (const auto &row : snapshot.rows) list << connectionRow(row);
            return Response::Ok(QJsonObject{{"running", true}, {"updated_at", snapshot.updatedAtMs}, {"connections", list}});
        }

        std::optional<Response> deleteConnections(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Required);
            const auto all = body.boolean(QStringLiteral("all"));
            if (body.failed()) return body.error();
            const bool byIds = body.has(QStringLiteral("ids"));
            if (byIds == all.has_value() || all == false) {
                return Answers::badRequest(QStringLiteral("Name the connections with either \"ids\" or \"all\": true"));
            }
            auto ids = byIds ? readConnectionIds(body.raw(QStringLiteral("ids"))) : QStringList();
            if (!ids) return Answers::badRequest(QStringLiteral("\"ids\" must be a non-empty array of connection ids"));
            if (desk.engine.runningSnapshot() == nullptr) return nothingToClose();
            if (!byIds) {
                for (const auto &row : desk.engine.connectionSnapshot().rows) {
                    if (row.closedAtMs == 0) *ids << row.id;
                }
            }

            const auto pending = Pending::start(desk.owner, call.respond, closeWaitMs,
                                                [] { return coreTrouble(QStringLiteral("FenOsa's core did not answer in time")); });
            desk.engine.closeConnections(*ids, desk.whileHere([pending](const Engine::ConnectionCloseResult &result) {
                answerOrLog(pending, closeAnswer(result));
            }));
            return std::nullopt;
        }
    }
}
