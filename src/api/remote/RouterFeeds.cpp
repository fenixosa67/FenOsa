// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterFeeds.hpp"

#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/api/remote/RouterViews.hpp"
#include "include/base/LogBuffer.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/EngineControl.h"
#include "include/engine/services/SettingsRegistry.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>

#include <algorithm>
#include <chrono>
#include <limits>
#include <utility>

namespace RemoteApi {
    namespace {
        constexpr qint64 longestHoldSeconds = 300;
        constexpr qint64 usualLineCount = 200;
        constexpr qint64 mostLines = 1000;

        struct Topic {
            Engine::ChangeTopic flag;
            const char *name;
        };

        constexpr std::array<Topic, 5> feedTopics{{
            {Engine::ChangeTopic::Status, "status"},
            {Engine::ChangeTopic::Groups, "groups"},
            {Engine::ChangeTopic::Profiles, "profiles"},
            {Engine::ChangeTopic::Tests, "tests"},
            {Engine::ChangeTopic::Settings, "settings"},
        }};

        // Another one for every run of the program, whose numbers begin anew.
        const QString &thisRun() {
            static const auto id = QStringLiteral("%1").arg(QRandomGenerator::system()->generate64(), 16, 16, QLatin1Char('0'));
            return id;
        }

        QByteArray statusFingerprint(Engine::EngineControl &engine) {
            auto status = Views::status(engine);
            if (auto profile = status["profile"].toObject(); !profile.isEmpty()) {
                // These two change all the time while a profile runs.
                profile.remove("traffic_up");
                profile.remove("traffic_down");
                status["profile"] = profile;
            }
            return QJsonDocument(status).toJson(QJsonDocument::Compact);
        }

        QByteArray groupsFingerprint() {
            const auto &groups = *Configs::dataManager->groupsRepo;
            QByteArray content;
            QDataStream stream(&content, QIODevice::WriteOnly);
            stream << groups.GetGroupsTabOrder();
            for (const int id : groups.GetAllGroupIds()) {
                const auto group = groups.GetGroup(id);
                if (group == nullptr) continue;
                stream << id << group->name << group->url << group->archive << group->sub_last_update << group->route_id
                       << group->import_sub_route << group->DisplayedProfiles();
            }
            return QCryptographicHash::hash(content, QCryptographicHash::Sha256);
        }

        QByteArray settingsFingerprint() { return QJsonDocument(Engine::SettingsRegistry::Values()).toJson(QJsonDocument::Compact); }
    }

    Feeds::Feeds(Engine::EngineControl &engine, QObject *owner) : engine(engine), owner(owner) {
        settling.setSingleShot(true);
        settling.setInterval(std::chrono::milliseconds(200));
        looking.setInterval(std::chrono::seconds(1));
        reading.setInterval(std::chrono::milliseconds(200));
        QObject::connect(&settling, &QTimer::timeout, owner, [this] { answerEvents(); });
        QObject::connect(&looking, &QTimer::timeout, owner, [this] { lookForChanges(); });
        QObject::connect(&reading, &QTimer::timeout, owner, [this] { answerLogs(); });
        QObject::connect(&engine, &Engine::EngineControl::changed, owner, [this](Engine::ChangeTopics topics) { changed(topics); });
    }

    QString Feeds::readCursor(const Request &request, Cursor &cursor) {
        const auto after = queryInteger(request, QStringLiteral("after"), 0, 0, std::numeric_limits<qint64>::max());
        if (!after) return QStringLiteral("\"after\" must be an integer, 0 or more");
        const auto seconds = queryInteger(request, QStringLiteral("timeout"), 0, 0, longestHoldSeconds);
        if (!seconds) return QStringLiteral("\"timeout\" must be an integer from 0 to %1 seconds").arg(longestHoldSeconds);
        cursor.known = request.query.value(QStringLiteral("instance")) == thisRun();
        cursor.after = static_cast<quint64>(*after);
        cursor.holdMs = static_cast<int>(*seconds * 1000);
        return {};
    }

    void Feeds::dropAnswered(QList<Held> &requests) {
        requests.removeIf([](const Held &held) { return !held.pending->isOpen(); });
    }

    bool Feeds::endWhenExiting() {
        if (!Configs::dataManager->settingsRepo->prepare_exit) return false;
        for (const auto &held : std::exchange(heldEvents, {})) held.pending->answer(Answers::exiting());
        for (const auto &held : std::exchange(heldLogs, {})) held.pending->answer(Answers::exiting());
        settling.stop();
        looking.stop();
        reading.stop();
        return true;
    }

    // ---- Events ----

    void Feeds::changed(Engine::ChangeTopics topics) {
        if (!topics) return;
        ++lastChange;
        for (size_t i = 0; i < feedTopics.size(); ++i) {
            if (topics.testFlag(feedTopics[i].flag)) lastChangeOf[i] = lastChange;
        }
        if (!heldEvents.isEmpty() && !settling.isActive()) settling.start();
    }

    bool Feeds::isAnyNewer(quint64 cursor) const {
        return std::any_of(lastChangeOf.begin(), lastChangeOf.end(), [cursor](quint64 change) { return change > cursor; });
    }

    Response Feeds::eventsSince(quint64 cursor, bool all) const {
        QJsonArray names;
        for (size_t i = 0; i < feedTopics.size(); ++i) {
            if (all || lastChangeOf[i] > cursor) names << QLatin1String(feedTopics[i].name);
        }
        return Response::Ok(QJsonObject{{"instance", thisRun()}, {"cursor", static_cast<qint64>(lastChange)}, {"changes", names}});
    }

    std::optional<Response> Feeds::events(const Request &request, const Responder &respond) {
        Cursor cursor;
        if (const auto wrong = readCursor(request, cursor); !wrong.isEmpty()) return Answers::badRequest(wrong);
        if (!cursor.known || cursor.holdMs == 0 || isAnyNewer(cursor.after)) return eventsSince(cursor.after, !cursor.known);
        const auto pending = Pending::start(owner, respond, cursor.holdMs, [this, after = cursor.after] { return eventsSince(after, false); });
        heldEvents << Held{.pending = pending, .after = cursor.after};
        if (!looking.isActive()) {
            looking.start();
            lookForChanges(); // nobody has looked for a while
        }
        return std::nullopt;
    }

    void Feeds::answerEvents() {
        if (endWhenExiting()) return;
        for (const auto &held : std::as_const(heldEvents)) {
            if (isAnyNewer(held.after)) held.pending->answer(eventsSince(held.after, false));
        }
        dropAnswered(heldEvents);
    }

    void Feeds::lookForChanges() {
        if (endWhenExiting()) return;
        dropAnswered(heldEvents);
        // Not already when the last request is answered: most clients ask again at once.
        if (heldEvents.isEmpty()) return looking.stop();
        const auto status = statusFingerprint(engine);
        if (lastStatus && *lastStatus != status) changed(Engine::ChangeTopic::Status);
        lastStatus = status;
        changed(changesInDatabase());
    }

    Engine::ChangeTopics Feeds::changesInDatabase() {
        const auto &data = *Configs::dataManager;
        Snapshot now{
            .groupsRevision = data.groupsRepo->Revision(),
            .profilesRevision = data.profilesRepo->Revision(),
            .routesRevision = data.routesRepo->Revision(),
            .settingsRevision = data.settingsRepo->Revision(),
        };
        // Reading them all costs time, so only after a write.
        const bool isFirst = !lastSeen;
        const auto before = lastSeen.value_or(now);
        now.groups = isFirst || now.groupsRevision != before.groupsRevision ? groupsFingerprint() : before.groups;
        now.settings = isFirst || now.settingsRevision != before.settingsRevision ? settingsFingerprint() : before.settings;
        lastSeen = now;
        if (isFirst) return {};

        Engine::ChangeTopics topics;
        if (now.groups != before.groups) topics |= Engine::ChangeTopic::Groups | Engine::ChangeTopic::Profiles;
        if (now.profilesRevision != before.profilesRevision) topics |= Engine::ChangeTopic::Profiles;
        if (now.routesRevision != before.routesRevision) topics |= Engine::ChangeTopic::Status;
        if (now.settings != before.settings) topics |= Engine::ChangeTopic::Settings | Engine::ChangeTopic::Status;
        return topics;
    }

    // ---- Logs ----

    Response Feeds::logsSince(bool known, quint64 cursor, int limit) {
        const auto slice = known ? Logging::BufferedLinesAfter(cursor, limit) : Logging::BufferedTail(limit);
        QJsonArray lines;
        for (const auto &line : slice.lines) {
            lines << QJsonObject{{"seq", static_cast<qint64>(line.seq)}, {"time", line.time}, {"text", line.text}};
        }
        quint64 next = known ? cursor : slice.newestSeq;
        if (!slice.lines.isEmpty()) next = slice.lines.last().seq;
        // Lines that the client has not had and that are held no longer.
        const quint64 oldest = slice.oldestSeq > 0 ? slice.oldestSeq : slice.newestSeq + 1;
        const quint64 missed = known && oldest > cursor + 1 ? oldest - cursor - 1 : 0;
        return Response::Ok(QJsonObject{
            {"instance", thisRun()},
            {"cursor", static_cast<qint64>(next)},
            {"more", slice.more},
            {"dropped", static_cast<qint64>(missed)},
            {"lines", lines},
        });
    }

    std::optional<Response> Feeds::logs(const Request &request, const Responder &respond) {
        Cursor cursor;
        if (const auto wrong = readCursor(request, cursor); !wrong.isEmpty()) return Answers::badRequest(wrong);
        const auto count = queryInteger(request, QStringLiteral("limit"), usualLineCount, 1, mostLines);
        if (!count) return Answers::badRequest(QStringLiteral("\"limit\" must be an integer from 1 to %1").arg(mostLines));

        const int limit = static_cast<int>(*count);
        if (!cursor.known || cursor.holdMs == 0 || Logging::BufferedNewestSeq() > cursor.after) return logsSince(cursor.known, cursor.after, limit);
        const auto pending = Pending::start(owner, respond, cursor.holdMs, [after = cursor.after, limit] { return logsSince(true, after, limit); });
        heldLogs << Held{.pending = pending, .after = cursor.after, .limit = limit};
        if (!reading.isActive()) reading.start();
        return std::nullopt;
    }

    void Feeds::answerLogs() {
        if (endWhenExiting()) return;
        const auto newest = Logging::BufferedNewestSeq();
        for (const auto &held : std::as_const(heldLogs)) {
            if (newest > held.after) held.pending->answer(logsSince(true, held.after, held.limit));
        }
        dropAnswered(heldLogs);
        if (heldLogs.isEmpty()) reading.stop();
    }
}
