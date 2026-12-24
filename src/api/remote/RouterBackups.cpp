// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterBackupParts.hpp"

#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/engine/services/BackupArchive.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>

#include <algorithm>
#include <limits>

// The endpoints that make a backup and hand it over in slices.
namespace RemoteApi {
    namespace {
        namespace Archive = Engine::BackupArchive;

        constexpr int buildWaitSeconds = 120;
        constexpr qint64 usualSlice = 4 * 1024 * 1024;
        constexpr qint64 longestSlice = 16 * 1024 * 1024;

        struct BuiltBackup {
            QString error;
            qint64 size = 0;
            QString sha256;
            Configs::BackupParts parts; // what it really holds: icons only when there are any
        };

        // Any thread.
        BuiltBackup buildBackup(const Configs::BackupParts &parts, const QString &path) {
            BuiltBackup built;
            built.error = Archive::Build(parts, path, &built.parts);
            if (!built.error.isEmpty()) return built;
            QFile file(path);
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) {
                built.error = QStringLiteral("Could not read the backup: %1").arg(file.errorString());
                return built;
            }
            built.size = file.size();
            built.sha256 = QString::fromLatin1(hash.result().toHex());
            return built;
        }

        QJsonObject describeBackup(const Transfer &backup) {
            return {
                {"id", backup.id},
                {"size", backup.size},
                {"sha256", backup.sha256},
                {"parts", QJsonArray::fromStringList(backup.parts)},
            };
        }

        Response unknownBackup(int id) { return Answers::notFound(QStringLiteral("Unknown backup %1").arg(id)); }
    }

    // ---- The parts of a backup ----

    QStringList readPartNames(BodyReader &body) {
        const auto refuse = [&body](const QString &message) {
            body.fail(Answers::badRequest(message));
            return QStringList();
        };
        const auto key = QStringLiteral("parts");
        if (body.failed() || !body.has(key)) return {};
        const auto sent = body.raw(key);
        const auto list = sent.toArray();
        const bool allText = std::all_of(list.begin(), list.end(), [](const QJsonValue &name) { return name.isString(); });
        if (!sent.isArray() || !allText) return refuse(QStringLiteral("\"parts\" must be an array of part names"));
        if (list.isEmpty()) return refuse(QStringLiteral("\"parts\" names no part"));

        QStringList names;
        for (const auto &name : list) names << name.toString();
        names.removeDuplicates();
        Configs::BackupParts parts;
        QString unknown;
        if (Archive::PartsFromNames(names, &parts, &unknown)) return names;
        return refuse(QStringLiteral("Unknown part \"%1\"; the parts are profiles, routes, settings, otp, ip_lists and icons").arg(unknown));
    }

    Configs::BackupParts partsNamed(const QStringList &names) {
        Configs::BackupParts parts;
        QString unknown;
        Archive::PartsFromNames(names, &parts, &unknown);
        return parts;
    }

    namespace Handlers {
        std::optional<Response> postBackup(Desk &desk, const Call &call) {
            BodyReader body(call.request, BodyReader::Body::Optional);
            const auto patience = body.patience(true, buildWaitSeconds);
            const auto names = readPartNames(body);
            if (body.failed()) return body.error();
            if (desk.transfers.isFull(Transfer::Kind::Backup)) {
                return Answers::busy(QStringLiteral("FenOsa keeps %1 backups at most; delete one first").arg(Transfers::limit));
            }

            const Configs::BackupParts everything{.profiles = true, .routes = true, .settings = true, .otp = true, .ipLists = true, .icons = true};
            const auto parts = names.isEmpty() ? everything : partsNamed(names);
            Archive::Prepare(parts);
            const auto backup = desk.transfers.add(Transfer::Kind::Backup, Transfers::newPath(Transfer::Kind::Backup));
            const auto inProgress = [id = backup->id] { return Response::Ok(QJsonObject{{"id", id}, {"state", QStringLiteral("building")}}, 202); };
            const auto pending = patience.wait ? Pending::start(desk.owner, call.respond, patience.timeoutMs, inProgress) : nullptr;

            const auto build = [parts](const QString &path) { return buildBackup(parts, path); };
            const auto done = [&desk](const TransferPtr &backup, const PendingPtr &pending, const BuiltBackup &built) {
                if (!built.error.isEmpty()) {
                    desk.transfers.remove(backup);
                    answerOrLog(pending, Answers::internal(built.error));
                    return;
                }
                backup->size = built.size;
                backup->sha256 = built.sha256;
                backup->parts = Archive::PartNames(built.parts);
                backup->isComplete = true;
                answerOrLog(pending, Response::Ok(describeBackup(*backup)));
            };
            desk.transfers.inBackground(backup, pending, build, done);
            return pending == nullptr ? std::optional(inProgress()) : std::nullopt;
        }

        std::optional<Response> getBackup(Desk &desk, const Call &call) {
            constexpr auto least = std::numeric_limits<qint64>::min();
            constexpr auto most = std::numeric_limits<qint64>::max();
            const auto offset = queryInteger(call.request, QStringLiteral("offset"), 0, least, most);
            const auto length = queryInteger(call.request, QStringLiteral("length"), usualSlice, least, most);
            if (!offset || !length) return Answers::badRequest(QStringLiteral("\"offset\" and \"length\" must be integers"));
            if (*offset < 0 || *length < 1 || *length > longestSlice) {
                return Answers::badRequest(
                    QStringLiteral("\"offset\" must not be negative and \"length\" must be from 1 to %1").arg(longestSlice));
            }

            const auto backup = desk.transfers.use(Transfer::Kind::Backup, call.id);
            if (backup == nullptr) return unknownBackup(call.id);
            if (backup->isWorking) return Answers::busy(QStringLiteral("The backup is still being built"));
            if (*offset > backup->size) {
                return Answers::badRequest(QStringLiteral("\"offset\" is past the end of the %1-byte backup").arg(backup->size));
            }
            const auto wanted = std::min(*length, backup->size - *offset);
            QFile file(backup->path);
            QByteArray slice;
            if (file.open(QIODevice::ReadOnly) && file.seek(*offset)) slice = file.read(wanted);
            if (slice.size() != wanted) return Answers::internal(QStringLiteral("Could not read the backup: %1").arg(file.errorString()));

            auto answer = describeBackup(*backup);
            answer["offset"] = *offset;
            answer["data"] = QString::fromLatin1(slice.toBase64());
            answer["eof"] = *offset + wanted >= backup->size;
            return Response::Ok(answer);
        }

        std::optional<Response> deleteBackup(Desk &desk, const Call &call) {
            const auto tooEarly = Answers::notFound(QStringLiteral("Backup %1 was deleted before it was built").arg(call.id));
            if (!desk.transfers.cancel(Transfer::Kind::Backup, call.id, tooEarly)) return unknownBackup(call.id);
            return Response::Ok(QJsonObject{{"deleted", call.id}});
        }
    }
}
