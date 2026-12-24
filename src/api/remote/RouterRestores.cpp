// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterBackupParts.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/EngineControl.h"
#include "include/engine/services/BackupArchive.h"
#include "include/engine/services/SettingsRegistry.h"
#include "include/subscription/GroupUpdater.h"

#include <QFile>
#include <QJsonArray>
#include <QTimer>

#include <algorithm>

// The endpoints that take an archive in chunks, check it, and put it in the place of what FenOsa has.
namespace RemoteApi {
    namespace {
        namespace Archive = Engine::BackupArchive;

        constexpr int inspectWaitSeconds = 120;
        constexpr int applyWaitSeconds = 60;
        constexpr qint64 longestChunk = 512 * 1024;
        constexpr qint64 biggestArchive = 1024 * 1024 * 1024;
        constexpr int restartAgainMs = 1000;

        Response unknownRestore(int id) { return Answers::notFound(QStringLiteral("Unknown restore %1").arg(id)); }

        Response badArchive(const QString &reason) { return Response::Error(422, QStringLiteral("invalid_archive"), reason); }

        QJsonObject describeUpload(const Transfer &upload) { return {{"id", upload.id}, {"size", upload.size}, {"received", upload.received}}; }

        QJsonObject inState(int id, const QString &state) { return {{"id", id}, {"state", state}}; }

        // ---- Receiving ----

        bool isSha256(const QString &text) {
            const auto isHex = [](QChar c) { return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f') || (c >= u'A' && c <= u'F'); };
            return text.size() == 64 && std::all_of(text.begin(), text.end(), isHex);
        }

        // Returns why it did not work; the file is as before then.
        std::optional<QString> appendChunk(Transfer &upload, const QByteArray &chunk) {
            QFile file(upload.path);
            if (!file.open(QIODevice::Append) || file.write(chunk) != chunk.size() || !file.flush()) {
                const auto reason = file.errorString();
                file.close();
                file.resize(upload.received); // the next chunk must not come after half of this one
                return reason;
            }
            upload.hash.addData(chunk);
            upload.received += chunk.size();
            return std::nullopt;
        }

        // Reads "data" and writes it to the file. Returns what is wrong with it.
        std::optional<Response> receiveChunk(Transfer &upload, const QString &data) {
            constexpr auto strictly = QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors;
            const auto decoded = QByteArray::fromBase64Encoding(data.toLatin1(), strictly);
            if (!decoded) return Answers::badRequest(QStringLiteral("\"data\" is not valid base64"));
            const auto &chunk = decoded.decoded;
            if (chunk.isEmpty() || chunk.size() > longestChunk) {
                return Answers::badRequest(QStringLiteral("\"data\" must decode to 1 to %1 bytes").arg(longestChunk));
            }
            if (upload.received + chunk.size() > upload.size) {
                return Answers::badRequest(QStringLiteral("The chunk ends past the announced size of %1 bytes").arg(upload.size));
            }
            const auto error = appendChunk(upload, chunk);
            if (!error) return std::nullopt;
            return Answers::internal(QStringLiteral("Could not write the upload: %1").arg(*error));
        }

        struct InspectedArchive {
            QString error;
            Archive::Info info;
        };

        // Any thread.
        InspectedArchive inspectArchive(const QString &path) {
            InspectedArchive inspected;
            inspected.error = Archive::Inspect(path, &inspected.info);
            if (inspected.error.isEmpty() && !inspected.info.available.any()) {
                inspected.error = QStringLiteral("The archive holds nothing FenOsa can restore");
            }
            return inspected;
        }

        void uploadInspected(Desk &desk, const TransferPtr &upload, const PendingPtr &pending, const InspectedArchive &inspected) {
            if (inspected.error.isEmpty()) {
                upload->isComplete = true;
                upload->parts = Archive::PartNames(inspected.info.available);
                upload->archive = QJsonObject{
                    {"created_at", inspected.info.createdAt},
                    {"platform", inspected.info.platform},
                    {"parts", QJsonArray::fromStringList(upload->parts)},
                };
                auto answer = describeUpload(*upload);
                answer["archive"] = upload->archive;
                answerOrLog(pending, Response::Ok(answer));
            } else if (pending != nullptr && pending->isOpen()) {
                desk.transfers.remove(upload);
                pending->answer(badArchive(inspected.error));
            } else {
                upload->refusal = inspected.error; // for the client's next request
                LogForUser(QStringLiteral("[API] Restore %1 refused: %2").arg(upload->id).arg(inspected.error));
            }
        }

        // ---- Applying ----

        // The settings and the icons only when the client names them.
        Configs::BackupParts partsToRestore(BodyReader &body, const Transfer &upload) {
            auto names = readPartNames(body);
            if (names.isEmpty()) {
                names = upload.parts;
                names.removeAll(QStringLiteral("settings"));
                names.removeAll(QStringLiteral("icons"));
            }
            for (const auto &name : std::as_const(names)) {
                if (!upload.parts.contains(name)) body.fail(Answers::badRequest(QStringLiteral("The archive has no \"%1\"").arg(name)));
            }
            const auto parts = partsNamed(names);
            if (!parts.any()) {
                body.fail(Answers::badRequest(
                    QStringLiteral("The archive holds only settings or icons; name them in \"parts\" to restore them")));
            }
            return parts;
        }

        // Whether something works with the data that the archive would replace.
        std::optional<Response> dataInUse(const Desk &desk) {
            if (desk.engine.testsRunning()) return Answers::busy(QStringLiteral("A test is running"));
            if (!Subscription::updater()->IsIdle()) return Answers::busy(QStringLiteral("A subscription update is running"));
            return std::nullopt;
        }

        // Asks again as long as something else holds the exit up: FenOsa must not go on with the replaced database.
        void restartSurely(Engine::EngineControl &engine, QObject *owner) {
            if (engine.requestExit(Engine::ExitReason::Restart) || Configs::dataManager->settingsRepo->prepare_exit) return;
            QTimer::singleShot(restartAgainMs, owner, [&engine, owner] { restartSurely(engine, owner); });
        }

        // No profile runs any more. While the last one was stopping, everything else could change.
        Response applyRestore(Desk &desk, int id, const Configs::BackupParts &parts) {
            const auto upload = desk.transfers.find(Transfer::Kind::Restore, id);
            if (upload == nullptr) return Answers::notFound(QStringLiteral("Restore %1 was deleted before it was applied").arg(id));
            if (Configs::dataManager->settingsRepo->prepare_exit) return Answers::exiting();
            if (const auto inUse = dataInUse(desk)) return *inUse;

            Archive::ApplyResult result;
            const auto error = Archive::Apply(upload->path, parts, Engine::SettingsRegistry::HostKeys(), &result, true);
            if (result.refused) return badArchive(error);
            if (!error.isEmpty()) return Answers::internal(error);
            desk.transfers.remove(upload);
            desk.restarting = true;
            return Response::Ok(QJsonObject{
                {"restored", QJsonArray::fromStringList(Archive::PartNames(result.restored))},
                {"skipped_rules", result.skippedRules},
                {"restarting", true},
            });
        }

        struct CheckedContent {
            QString error;
            bool isRefused = false; // the archive is at fault, not FenOsa
        };
    }

    namespace Handlers {
        std::optional<Response> postRestore(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Required);
            const auto size = body.integer(QStringLiteral("size"));
            const auto sha256 = body.text(QStringLiteral("sha256"));
            if (body.failed()) return body.error();
            if (!size || !sha256) return Answers::badRequest(QStringLiteral("\"size\" and \"sha256\" are required"));
            if (*size > biggestArchive) return Response::Error(413, QStringLiteral("too_large"), QStringLiteral("An archive may be 1 GiB at most"));
            if (*size < 1) return Answers::badRequest(QStringLiteral("\"size\" must be at least 1"));
            if (!isSha256(*sha256)) return Answers::badRequest(QStringLiteral("\"sha256\" must be 64 hexadecimal digits"));
            if (desk.transfers.isFull(Transfer::Kind::Restore)) {
                return Answers::busy(QStringLiteral("%1 uploads are already open; finish or delete one first").arg(Transfers::limit));
            }

            QFile file(Transfers::newPath(Transfer::Kind::Restore));
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                return Answers::internal(QStringLiteral("Could not create the upload: %1").arg(file.errorString()));
            }
            const auto upload = desk.transfers.add(Transfer::Kind::Restore, file.fileName());
            upload->size = *size;
            upload->sha256 = sha256->toLower();
            return Response::Ok(QJsonObject{{"id", upload->id}, {"chunk_limit", longestChunk}});
        }

        std::optional<Response> putRestoreChunk(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Required);
            const auto offset = body.integer(QStringLiteral("offset"));
            const auto data = body.text(QStringLiteral("data"));
            const auto patience = body.patience(true, inspectWaitSeconds);
            if (body.failed()) return body.error();
            if (!offset || !data) return Answers::badRequest(QStringLiteral("\"offset\" and \"data\" are required"));

            const auto upload = desk.transfers.use(Transfer::Kind::Restore, call.id);
            if (upload == nullptr) return unknownRestore(call.id);
            if (!upload->refusal.isEmpty()) return badArchive(upload->refusal);
            if (upload->isWorking) return Answers::busy(QStringLiteral("The archive is being checked"));
            if (upload->isComplete) return Answers::badRequest(QStringLiteral("The upload is already complete"));
            if (*offset != upload->received) {
                return Response::Error(409, QStringLiteral("bad_offset"), QStringLiteral("Expected offset %1").arg(upload->received));
            }
            if (const auto wrong = receiveChunk(*upload, *data)) return wrong;
            if (upload->received < upload->size) return Response::Ok(describeUpload(*upload));

            const auto digest = QString::fromLatin1(upload->hash.result().toHex());
            if (digest != upload->sha256) {
                desk.transfers.remove(upload);
                const auto message = QStringLiteral("The upload's SHA-256 is %1, not the announced %2; it was discarded");
                return Response::Error(422, QStringLiteral("checksum_mismatch"), message.arg(digest, upload->sha256));
            }
            const auto inProgress = [id = call.id] { return Response::Ok(inState(id, QStringLiteral("inspecting")), 202); };
            const auto pending = patience.wait ? Pending::start(desk.owner, call.respond, patience.timeoutMs, inProgress) : nullptr;
            const auto done = [&desk](const TransferPtr &upload, const PendingPtr &pending, const InspectedArchive &inspected) {
                uploadInspected(desk, upload, pending, inspected);
            };
            desk.transfers.inBackground(upload, pending, inspectArchive, done);
            return pending == nullptr ? std::optional(inProgress()) : std::nullopt;
        }

        std::optional<Response> getRestore(Desk &desk, const Call &call) {
            const auto upload = desk.transfers.use(Transfer::Kind::Restore, call.id);
            if (upload == nullptr) return unknownRestore(call.id);
            auto answer = describeUpload(*upload);
            answer["state"] = QStringLiteral("uploading");
            if (upload->isComplete) {
                answer["state"] = QStringLiteral("complete");
                answer["archive"] = upload->archive;
            }
            if (upload->isWorking) answer["state"] = QStringLiteral("inspecting");
            if (!upload->refusal.isEmpty()) {
                answer["state"] = QStringLiteral("failed");
                answer["error"] = upload->refusal;
            }
            return Response::Ok(answer);
        }

        std::optional<Response> deleteRestore(Desk &desk, const Call &call) {
            const auto tooEarly = Answers::notFound(QStringLiteral("Restore %1 was deleted before its archive was checked").arg(call.id));
            if (!desk.transfers.cancel(Transfer::Kind::Restore, call.id, tooEarly)) return unknownRestore(call.id);
            return Response::Ok(QJsonObject{{"deleted", call.id}});
        }

        std::optional<Response> postRestoreApply(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Optional);
            const auto patience = body.patience(true, applyWaitSeconds);
            if (body.failed()) return body.error();
            const int id = call.id;
            const auto upload = desk.transfers.use(Transfer::Kind::Restore, id);
            if (upload == nullptr) return unknownRestore(id);
            if (!upload->refusal.isEmpty()) return badArchive(upload->refusal);
            if (upload->isWorking) return Answers::busy(QStringLiteral("The archive is still being checked"));
            if (!upload->isComplete) return Response::Error(409, QStringLiteral("incomplete"), QStringLiteral("The upload is not complete"));
            const auto parts = partsToRestore(body, *upload);
            if (body.failed()) return body.error();
            if (desk.connector.isBusy()) return Answers::connectionBusy();
            if (const auto inUse = dataInUse(desk)) return inUse;

            const auto inProgress = [id] { return Response::Ok(inState(id, QStringLiteral("applying")), 202); };
            const auto pending = patience.wait ? Pending::start(desk.owner, call.respond, patience.timeoutMs, inProgress) : nullptr;
            const auto apply = [&desk, id, parts, pending] {
                const auto answer = applyRestore(desk, id, parts);
                answerOrLog(pending, answer);
                if (answer.status == 200) restartSurely(desk.engine, desk.owner); // only noted there, so the answer is out first
            };
            // Before the running profile is stopped, so that a bad archive leaves it alone.
            const auto check = [parts](const QString &path) {
                CheckedContent checked;
                checked.error = Archive::CheckUntrusted(path, parts, &checked.isRefused);
                return checked;
            };
            const auto done = [&desk, apply](const TransferPtr &, const PendingPtr &pending, const CheckedContent &checked) {
                if (!checked.error.isEmpty()) {
                    answerOrLog(pending, checked.isRefused ? badArchive(checked.error) : Answers::internal(checked.error));
                } else if (const auto busy = desk.connector.afterStop(true, apply)) {
                    answerOrLog(pending, *busy);
                }
            };
            desk.transfers.inBackground(upload, pending, check, done);
            return pending == nullptr ? std::optional(inProgress()) : std::nullopt;
        }
    }
}
