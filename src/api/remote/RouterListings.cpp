// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterAnswers.hpp"
#include "include/api/remote/RouterDesk.hpp"
#include "include/api/remote/RouterEndpoints.hpp"
#include "include/api/remote/RouterReaders.hpp"
#include "include/api/remote/RouterViews.hpp"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"

#include <QJsonArray>
#include <QSet>
#include <QStringList>

// The endpoints that list the groups and the profiles.
namespace RemoteApi {
    namespace {
        struct ProfileQuery {
            NameFilter filter;
            QList<int> ids;     // in the order of the answer, each once
            QStringList fields; // empty: everything about a profile
        };

        // "1, 2,2": each once.
        std::optional<QList<int>> readIdList(const QString &text) {
            QList<int> ids;
            QSet<int> seen;
            for (const auto &part : text.split(u',', Qt::SkipEmptyParts)) {
                bool isNumber = false;
                const int id = part.trimmed().toInt(&isNumber);
                if (!isNumber) return std::nullopt;
                if (!seen.contains(id)) ids << id;
                seen << id;
            }
            return ids;
        }

        QList<int> everyProfile() {
            QList<int> ids;
            QSet<int> seen;
            for (const int groupId : Views::groupOrder()) {
                const auto group = Configs::dataManager->groupsRepo->GetGroup(groupId);
                if (group == nullptr) continue;
                for (const int id : group->DisplayedProfiles()) {
                    if (!seen.contains(id)) ids << id;
                    seen << id;
                }
            }
            return ids;
        }

        std::optional<Response> readProfileQuery(const Request &request, ProfileQuery &query) {
            const auto &sent = request.query;
            if (const auto wrong = query.filter.set(sent.value(QStringLiteral("name"))); !wrong.isEmpty()) return Answers::badRequest(wrong);

            std::shared_ptr<Configs::Group> group;
            const bool inGroup = sent.contains(QStringLiteral("group"));
            if (inGroup) {
                bool isNumber = false;
                const int id = sent.value(QStringLiteral("group")).toInt(&isNumber);
                if (!isNumber) return Answers::badRequest(QStringLiteral("\"group\" must be a group id"));
                group = Configs::dataManager->groupsRepo->GetGroup(id);
                if (group == nullptr) return Answers::notFound(QStringLiteral("Unknown group %1").arg(id));
            }

            const bool byIds = sent.contains(QStringLiteral("ids"));
            const auto wanted = readIdList(sent.value(QStringLiteral("ids")));
            if (!wanted) return Answers::badRequest(QStringLiteral("\"ids\" must be comma-separated profile ids"));

            if (inGroup) {
                query.ids = Views::shownProfiles(*group);
                const QSet<int> chosen(wanted->begin(), wanted->end());
                if (byIds) query.ids.removeIf([&chosen](int id) { return !chosen.contains(id); });
            } else {
                query.ids = byIds ? *wanted : everyProfile();
            }

            // Names that the short form does not have are ignored, and with none that it has the answer is the long one.
            for (const auto &part : sent.value(QStringLiteral("fields")).split(u',', Qt::SkipEmptyParts)) query.fields << part.trimmed();
            const QStringList shortFields{QStringLiteral("id"), QStringLiteral("group"), QStringLiteral("name"), QStringLiteral("type")};
            query.fields.removeIf([&shortFields](const QString &field) { return !shortFields.contains(field); });
            return std::nullopt;
        }

        // Without loading the profiles, for lists of thousands.
        QJsonArray shortList(const ProfileQuery &query) {
            QJsonArray list;
            for (const auto &brief : Configs::dataManager->profilesRepo->GetProfileBriefs(query.ids)) {
                if (!query.filter.matches(brief.name)) continue;
                const QJsonObject all{{"id", brief.id}, {"group", brief.gid}, {"name", brief.name}, {"type", brief.type}};
                QJsonObject chosen;
                for (const auto &field : query.fields) chosen[field] = all[field];
                list << chosen;
            }
            return list;
        }
    }

    namespace Handlers {
        std::optional<Response> getStatus(Desk &desk, const Call &) { return desk.connector.done(); }

        std::optional<Response> getGroups(Desk &, const Call &) {
            QJsonArray list;
            for (const int id : Views::groupOrder()) {
                if (const auto group = Configs::dataManager->groupsRepo->GetGroup(id)) list << Views::group(*group);
            }
            return Response::Ok(QJsonObject{{"groups", list}});
        }

        std::optional<Response> getProfiles(Desk &desk, const Call &call) {
            ProfileQuery query;
            if (const auto wrong = readProfileQuery(call.request, query)) return wrong;
            QJsonArray list;
            if (query.fields.isEmpty()) {
                for (const auto &profile : Views::profilesNamed(query.filter, query.ids)) list << Views::profile(desk.engine, profile);
            } else {
                list = shortList(query);
            }
            return Response::Ok(QJsonObject{{"profiles", list}});
        }

        std::optional<Response> getProfile(Desk &desk, const Call &call) {
            const auto profile = Configs::dataManager->profilesRepo->GetProfile(call.id);
            if (profile == nullptr) return Answers::notFound(QStringLiteral("Unknown profile %1").arg(call.id));
            return Response::Ok(Views::profile(desk.engine, profile));
        }
    }
}
