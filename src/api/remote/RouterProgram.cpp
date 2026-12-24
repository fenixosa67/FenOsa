// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/database/DatabaseManager.h"
#include "include/engine/EngineControl.h"
#include "include/engine/services/AssetUpdates.h"
#include "include/engine/services/SettingsRegistry.h"

#include <QJsonArray>

// The endpoints about FenOsa itself: its settings, the files it downloads, and leaving it.
namespace RemoteApi {
    namespace {
        namespace Assets = Engine::AssetUpdates;

        constexpr int ruleSetsWaitSeconds = 90;
        constexpr int geoAssetsWaitSeconds = 300;

        // ---- Rule-sets ----

        Response noRuleSetLoaded() {
            return Response::Error(409, QStringLiteral("not_running"), QStringLiteral("No profile runs, so no rule-set is loaded"));
        }

        // The core reports a failure as "tag: error".
        QJsonObject ruleSetFailure(const QString &line) {
            const auto colon = line.indexOf(QLatin1String(": "));
            if (colon < 0) return {{"tag", QString()}, {"error", line}};
            return {{"tag", line.left(colon)}, {"error", line.mid(colon + 2)}};
        }

        Response ruleSetsAnswer(const Assets::RuleSetResult &result) {
            if (!result.coreReachable) {
                const auto reason = result.error.isEmpty() ? QStringLiteral("FenOsa's core process is not reachable") : result.error;
                return Response::Error(503, QStringLiteral("core_unavailable"), reason);
            }
            if (result.notRunning) return noRuleSetLoaded();
            QJsonArray failures;
            for (const auto &line : result.failures) failures << ruleSetFailure(line);
            return Response::Ok(QJsonObject{{"updated", result.updated}, {"failures", failures}});
        }

        // ---- Geo files ----

        std::optional<Assets::GeoFile> geoFileNamed(const QString &name) {
            if (name == QLatin1String("geoip")) return Assets::GeoFile::GeoIp;
            if (name == QLatin1String("geosite")) return Assets::GeoFile::GeoSite;
            return std::nullopt;
        }

        // Each once. Nothing when the list is empty or names anything else.
        QList<Assets::GeoFile> geoFilesNamed(const QJsonValue &names) {
            QList<Assets::GeoFile> files;
            for (const auto &name : names.toArray()) {
                const auto file = geoFileNamed(name.toString());
                if (!file) return {};
                if (!files.contains(*file)) files << *file;
            }
            return files;
        }

        Response geoFilesAnswer(const QList<Assets::GeoFileResult> &results) {
            QJsonArray files;
            for (const auto &result : results) {
                QJsonObject file{{"name", result.fileName}, {"ok", result.error.isEmpty()}};
                if (!result.error.isEmpty()) file["error"] = result.error;
                else if (result.skipped) file["skipped"] = true;
                files << file;
            }
            return Response::Ok(QJsonObject{{"files", files}});
        }
    }

    namespace Handlers {
        // ---- Settings ----

        std::optional<Response> getSettings(Desk &, const Call &) {
            return Response::Ok(QJsonObject{{"settings", Engine::SettingsRegistry::Values()}});
        }

        std::optional<Response> putSettings(Desk &desk, const Call &call) {
            const BodyReader body(call.request, BodyReader::Body::Required);
            if (body.failed()) return body.error();
            const auto wanted = body.raw(QStringLiteral("settings"));
            if (!wanted.isObject()) return Answers::badRequest(QStringLiteral("\"settings\" must be an object of setting values"));
            // A start and a test read the settings on other threads.
            if (desk.connector.isBusy()) return Answers::connectionBusy();
            if (desk.engine.testsRunning()) return Answers::busy(QStringLiteral("A test is running"));

            const Engine::SettingsRegistry::Context context{.systemProxyOn = Configs::dataManager->settingsRepo->spmode_system_proxy};
            Engine::SettingsRegistry::PutResult result;
            if (const auto refused = Engine::SettingsRegistry::Put(wanted.toObject(), context, &result)) return Answers::ofService(*refused);
            if (!result.changed.isEmpty()) desk.feeds.changed(Engine::ChangeTopic::Settings | Engine::ChangeTopic::Status);
            return Response::Ok(QJsonObject{
                {"settings", Engine::SettingsRegistry::Values()},
                {"changed", QJsonArray::fromStringList(result.changed)},
                {"restart_needed", desk.engine.restartPending()},
            });
        }

        // ---- Downloaded files ----

        std::optional<Response> postRuleSetsUpdate(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Optional);
            const auto patience = body.patience(true, ruleSetsWaitSeconds);
            if (body.failed()) return body.error();
            if (desk.engine.runningSnapshot() == nullptr) return noRuleSetLoaded();

            const auto pending = Pending::start(desk.owner, call.respond, patience.limitMs(),
                                                [] { return Response::Ok(QJsonObject{{"state", QStringLiteral("updating")}}, 202); });
            const auto updated = [pending](const Assets::RuleSetResult &result) { pending->answer(ruleSetsAnswer(result)); };
            if (!Assets::UpdateRuleSets(desk.whileHere(updated))) {
                pending->answer(Answers::busy(QStringLiteral("A rule-set update is already running")));
            }
            return std::nullopt;
        }

        std::optional<Response> getGeoAssets(Desk &, const Call &) {
            QJsonArray files;
            for (const auto &file : Assets::GeoStatus()) {
                files << QJsonObject{
                    {"name", file.fileName},
                    {"url", file.url},
                    {"present", file.present},
                    {"size", file.size},
                    {"updated_at", file.modifiedAt},
                };
            }
            return Response::Ok(QJsonObject{{"files", files}});
        }

        std::optional<Response> postGeoAssetsUpdate(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Optional);
            Assets::GeoRequest wanted;
            wanted.onlyMissing = body.boolean(QStringLiteral("only_missing")).value_or(false);
            const auto patience = body.patience(true, geoAssetsWaitSeconds);
            if (body.failed()) return body.error();
            if (body.has(QStringLiteral("files"))) {
                wanted.files = geoFilesNamed(body.raw(QStringLiteral("files")));
                if (wanted.files.isEmpty()) return Answers::badRequest(QStringLiteral("\"files\" must be a non-empty array of geoip and geosite"));
            }

            const auto pending = Pending::start(desk.owner, call.respond, patience.limitMs(),
                                                [] { return Response::Ok(QJsonObject{{"state", QStringLiteral("downloading")}}, 202); });
            const auto updated = [pending](const QList<Assets::GeoFileResult> &results) { pending->answer(geoFilesAnswer(results)); };
            if (!Assets::UpdateGeoAssets(wanted, desk.whileHere(updated))) {
                pending->answer(Answers::busy(QStringLiteral("One of the files is already downloading")));
            }
            return std::nullopt;
        }

        // ---- Leaving ----
        // The engine only notes the wish, so the answer is out before anything is torn down.

        std::optional<Response> postRestart(Desk &desk, const Call &call) {
            const BodyReader body(call.request, BodyReader::Body::Optional);
            if (body.failed()) return body.error();
            if (desk.connector.isBusy()) return Answers::connectionBusy(); // maybe a restore that is about to replace the database
            const bool resume = desk.engine.resumesOnBoot() && desk.engine.runningSnapshot() != nullptr;
            if (!desk.engine.requestExit(Engine::ExitReason::Restart)) return Answers::exiting();
            return Response::Ok(QJsonObject{{"restarting", true}, {"resume", resume}}, 202);
        }

        std::optional<Response> postShutdown(Desk &desk, const Call &call) {
            const BodyReader body(call.request, BodyReader::Body::Optional);
            if (body.failed()) return body.error();
            if (desk.connector.isBusy()) return Answers::connectionBusy();
            if (!desk.engine.requestExit(Engine::ExitReason::None)) return Answers::exiting();
            return Response::Ok(QJsonObject{{"stopping", true}}, 202);
        }
    }
}
