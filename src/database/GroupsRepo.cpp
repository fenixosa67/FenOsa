// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/GroupsRepo.h"

#include "include/base/Json.h"
#include "include/base/Log.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/database/EntityIds.h"
#include "include/database/ProfilesRepo.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <tuple>

namespace Configs {
    namespace {
        // What is saved of a group, in the order in which both `write` and `read` go through it.
        const std::string SavedColumns =
            "id, archive, skip_auto_update, auto_clear_unavailable, name, url, info, sub_last_update, front_proxy_id, landing_proxy_id,"
            " route_id, import_sub_route, sub_options_json, sub_metadata_json, profiles_json, custom_order_json, pinned_json,"
            " sort_method, sort_descending, test_sort_by,"
            " traffic_sort_by, type_sort_by";

        const std::string UpdateSaved =
            " ON CONFLICT(id) DO UPDATE SET archive = excluded.archive, skip_auto_update = excluded.skip_auto_update,"
            " auto_clear_unavailable = excluded.auto_clear_unavailable, name = excluded.name, url = excluded.url, info = excluded.info,"
            " sub_last_update = excluded.sub_last_update, front_proxy_id = excluded.front_proxy_id,"
            " landing_proxy_id = excluded.landing_proxy_id, route_id = excluded.route_id, import_sub_route = excluded.import_sub_route,"
            " sub_options_json = excluded.sub_options_json, sub_metadata_json = excluded.sub_metadata_json,"
            " profiles_json = excluded.profiles_json, custom_order_json = excluded.custom_order_json, pinned_json = excluded.pinned_json,"
            " sort_method = excluded.sort_method, sort_descending = excluded.sort_descending, test_sort_by = excluded.test_sort_by,"
            " traffic_sort_by = excluded.traffic_sort_by, type_sort_by = excluded.type_sort_by, updated_at = strftime('%s', 'now')";

        QByteArray textOf(const QJsonObject &object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); }
        QByteArray textOf(const QList<int> &numbers) { return QJsonDocument(QListInt2QJsonArray(numbers)).toJson(QJsonDocument::Compact); }

        // The columns one after another.
        class Reader {
        public:
            explicit Reader(SQLite::Statement &row) : row(row) {}

            qint64 number() { return row.getColumn(column++).getInt64(); }
            int integer() { return static_cast<int>(number()); }
            bool flag() { return number() != 0; }
            QString text() { return TextOf(row, column++); }
            QJsonObject object() { return QJsonDocument::fromJson(row.getColumn(column++).getText()).object(); }
            QList<int> numbers() { return QJsonArray2QListInt(QJsonDocument::fromJson(row.getColumn(column++).getText()).array()); }

        private:
            SQLite::Statement &row;
            int column = 0;
        };

        GroupSortAction sortingOf(int method, bool descending) {
            if (method <= GroupSortMethod::Raw || method > GroupSortMethod::ByLatency) return {};
            return {static_cast<GroupSortMethod::GroupSortMethod>(method), descending};
        }
    }

    GroupsRepo::GroupsRepo(Database &database) : db(database) {
        openTables();
    }

    void GroupsRepo::openTables() {
        constexpr auto number = "INTEGER NOT NULL";
        constexpr auto zero = "INTEGER NOT NULL DEFAULT 0";
        constexpr auto none = "INTEGER NOT NULL DEFAULT -1";
        constexpr auto array = "TEXT NOT NULL DEFAULT '[]'";
        constexpr auto object = "TEXT NOT NULL DEFAULT '{}'";
        constexpr auto time = "INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))";
        db.ensureTable("groups", {{"id", "INTEGER PRIMARY KEY"},
                                  {"archive", zero},
                                  {"skip_auto_update", zero},
                                  {"auto_clear_unavailable", zero},
                                  {"name", "TEXT NOT NULL DEFAULT ''"},
                                  {"url", "TEXT"},
                                  {"info", "TEXT"},
                                  {"sub_last_update", zero},
                                  {"sub_options_json", object},
                                  {"sub_metadata_json", object},
                                  {"front_proxy_id", none},
                                  {"landing_proxy_id", none},
                                  {"route_id", none},
                                  {"import_sub_route", zero},
                                  {"profiles_json", array},
                                  {"test_sort_by", zero},
                                  {"traffic_sort_by", zero},
                                  {"type_sort_by", zero},
                                  {"sort_method", zero},
                                  {"sort_descending", zero},
                                  {"pinned_json", array},
                                  {"custom_order_json", array},
                                  {"created_at", time},
                                  {"updated_at", time}});
        db.ensureTable("groups_order", {{"group_id", "INTEGER NOT NULL PRIMARY KEY"}, {"display_order", number}});
        db.ensureTable("sub_country_verdicts", {{"gid", "INTEGER NOT NULL PRIMARY KEY"}, {"verdicts_json", object}});
    }

    bool GroupsRepo::write(const Group &group) const {
        const auto options = textOf(group.sub_options.ToJson());
        const auto about = textOf(group.sub_info.toJson());
        const auto row = std::make_tuple(
            group.id, group.archive, group.skip_auto_update, group.auto_clear_unavailable, group.name, group.url, group.info,
            group.sub_last_update, group.front_proxy_id, group.landing_proxy_id, group.route_id, group.import_sub_route, options, about,
            textOf(group.profiles), textOf(group.custom_order), textOf(group.pinned), group.sort.method, group.sort.descending, group.test_sort_by,
            group.traffic_sort_by, group.type_sort_by);
        std::string places = "?";
        for (std::size_t i = 1; i < std::tuple_size_v<decltype(row)>; ++i) places += ", ?";
        const auto insert = "INSERT INTO groups (" + SavedColumns + ") VALUES (" + places + ")" + UpdateSaved;
        return std::apply([&](const auto &...values) { return db.exec(insert, values...); }, row) >= 0;
    }

    // Under the lock.
    std::shared_ptr<Group> GroupsRepo::read(int id) const {
        const auto row = db.query("SELECT " + SavedColumns + " FROM groups WHERE id = ?", id);
        if (!row || !row->executeStep()) return nullptr;
        Reader next(*row);
        const auto group = NewGroup();
        group->id = next.integer();
        group->archive = next.flag();
        group->skip_auto_update = next.flag();
        group->auto_clear_unavailable = next.flag();
        group->name = next.text();
        group->url = next.text();
        group->info = next.text();
        group->sub_last_update = next.number();
        group->front_proxy_id = next.integer();
        group->landing_proxy_id = next.integer();
        group->route_id = next.integer();
        group->import_sub_route = next.flag();
        group->sub_options = SubscriptionOptions::FromJson(next.object());
        group->sub_info = SubUserInfo::fromJson(next.object());
        group->profiles = next.numbers();
        group->custom_order = next.numbers();
        group->pinned = next.numbers();
        const int method = next.integer();
        group->sort = sortingOf(method, next.flag());
        group->test_sort_by = static_cast<testBy>(next.integer());
        group->traffic_sort_by = static_cast<trafficBy>(next.integer());
        group->type_sort_by = static_cast<typeBy>(next.integer());

        // Older versions kept only the text that the subscription server sends about the traffic.
        if (!group->sub_info.valid && !group->info.isEmpty()) group->sub_info = ParseSubUserInfo(group->info);

        // Older versions could list a profile twice, and leave numbers of profiles that are gone among the pinned ones.
        QSet<int> seen;
        const bool repeated = group->profiles.removeIf([&seen](int profile) {
            if (seen.contains(profile)) return true;
            seen.insert(profile);
            return false;
        }) > 0;
        if (group->NormalizePins() || repeated) write(*group);
        return group;
    }

    std::shared_ptr<Group> GroupsRepo::NewGroup() {
        return std::make_shared<Group>();
    }

    bool GroupsRepo::AddGroup(const std::shared_ptr<Group> &group) {
        const QMutexLocker locker(&mutex);
        if (group->id >= 0) return false;
        const auto id = TakeIds(db, "group_last_id");
        if (!id) return false;
        group->id = *id;
        const bool added = db.transaction("GroupsRepo::AddGroup", [&] {
            return write(*group)
                   && db.execThrow("INSERT INTO groups_order (group_id, display_order) SELECT ?, COALESCE(MAX(display_order), 0) + 1 FROM groups_order", *id) > 0;
        });
        if (!added) {
            group->id = -1;
            return false;
        }
        groups[*id] = group;
        ++revision;
        return true;
    }

    std::shared_ptr<Group> GroupsRepo::GetGroup(int id) const {
        const QMutexLocker locker(&mutex);
        if (const auto known = groups.find(id); known != groups.end()) return known->second;
        auto group = read(id);
        if (group != nullptr) groups[id] = group;
        return group;
    }

    std::shared_ptr<Group> GroupsRepo::CurrentGroup() const {
        if (dataManager == nullptr || dataManager->settingsRepo == nullptr) return nullptr;
        return GetGroup(dataManager->settingsRepo->current_group);
    }

    QList<int> GroupsRepo::GetAllGroupIds() const {
        QList<int> ids;
        if (const auto row = db.query("SELECT id FROM groups ORDER BY id"))
            while (row->executeStep()) ids << row->getColumn(0).getInt();
        return ids;
    }

    bool GroupsRepo::saveWith(const std::shared_ptr<Group> &group, const std::function<bool()> &write) {
        if (group == nullptr || group->id < 0) return false;
        QMutexLocker locker(&mutex);
        if (deleted.contains(group->id)) {
            locker.unlock();
            LOG_DEBUG(QStringLiteral("Group %1 was deleted; not saving it").arg(group->id));
            return false;
        }
        if (!write()) return false;
        groups[group->id] = group;
        ++revision;
        return true;
    }

    bool GroupsRepo::Save(const std::shared_ptr<Group> &group) {
        return saveWith(group, [&] { return write(*group); });
    }

    bool GroupsRepo::DeleteGroup(int id) {
        const auto group = GetGroup(id);
        QSet<int> profiles;
        if (group != nullptr)
            for (const int profile : group->Profiles()) profiles.insert(profile);
        // The profiles are locked first and stay so to the end: none of them can be saved again in between.
        const bool gone = dataManager->profilesRepo->DeleteAndForget([&](QList<int> &forgotten) {
            const QMutexLocker locker(&mutex);
            const bool done = db.transaction("GroupsRepo::DeleteGroup", [&] {
                // Also those that belong to the group without being on its list.
                for (const auto owned = db.queryThrow("SELECT id FROM profiles WHERE gid = ?", id); owned->executeStep();)
                    profiles.insert(owned->getColumn(0).getInt());
                db.deleteByIds("profiles", "id", profiles.values());
                db.execThrow("DELETE FROM sub_country_verdicts WHERE gid = ?", id);
                db.execThrow("DELETE FROM groups_order WHERE group_id = ?", id);
                db.execThrow("DELETE FROM groups WHERE id = ?", id);
                return true;
            });
            if (!done) return false;
            groups.erase(id);
            if (group != nullptr) deleted.insert(id); // a number that was never used may still be given to a new group
            forgotten = profiles.values();
            ++revision;
            return true;
        });
        if (gone) ClearHopReferences(profiles);
        return gone;
    }

    QList<int> GroupsRepo::GetGroupsTabOrder() const {
        QList<int> order;
        if (const auto row = db.query("SELECT group_id FROM groups_order ORDER BY display_order"))
            while (row->executeStep()) order << row->getColumn(0).getInt();
        return order;
    }

    void GroupsRepo::SetGroupsTabOrder(const QList<int> &order) {
        const QMutexLocker locker(&mutex);
        QList<std::pair<int, int>> places;
        for (const int id : order)
            if (!deleted.contains(id)) places.emplaceBack(id, static_cast<int>(places.size()));
        db.transaction("GroupsRepo::SetGroupsTabOrder", [&] {
            db.execThrow("DELETE FROM groups_order");
            if (!places.isEmpty())
                db.insertRows("INSERT INTO groups_order (group_id, display_order)", places,
                              [](const auto &place) { return std::make_tuple(place.first, place.second); });
            return true;
        });
        ++revision;
    }

    QList<HopReference> GroupsRepo::HopReferences(const QSet<int> &profileIds, int exceptGroup) const {
        QList<HopReference> found;
        if (profileIds.isEmpty()) return found;
        for (const int id : GetAllGroupIds()) {
            const auto group = id == exceptGroup ? nullptr : GetGroup(id);
            if (group == nullptr) continue;
            if (profileIds.contains(group->front_proxy_id)) found << HopReference{id, group->name, HopRole::Front, group->front_proxy_id};
            if (profileIds.contains(group->landing_proxy_id)) found << HopReference{id, group->name, HopRole::Landing, group->landing_proxy_id};
        }
        return found;
    }

    QList<HopReference> GroupsRepo::ClearHopReferences(const QSet<int> &deletedProfileIds) {
        QList<HopReference> cleared;
        for (const auto &hop : HopReferences(deletedProfileIds)) {
            const auto group = GetGroup(hop.groupId);
            if (group == nullptr) continue;
            const bool front = hop.role == HopRole::Front;
            int &profile = front ? group->front_proxy_id : group->landing_proxy_id;
            if (profile != hop.profileId) continue; // chosen anew meanwhile
            profile = -1;
            if (!Save(group)) continue;
            LogForUser((front ? QStringLiteral("[Groups] %1: front proxy removed (its profile was deleted)")
                               : QStringLiteral("[Groups] %1: landing proxy removed (its profile was deleted)")).arg(hop.groupName));
            cleared << hop;
        }
        return cleared;
    }

    QHash<QByteArray, QString> GroupsRepo::CountryVerdicts(int gid) const {
        QHash<QByteArray, QString> verdicts;
        const auto row = db.query("SELECT verdicts_json FROM sub_country_verdicts WHERE gid = ?", gid);
        if (!row || !row->executeStep()) return verdicts;
        const auto saved = QJsonDocument::fromJson(row->getColumn(0).getText()).object();
        for (auto it = saved.begin(); it != saved.end(); ++it) {
            const auto digest = QByteArray::fromBase64(it.key().toLatin1());
            const auto country = it->toString();
            if (!digest.isEmpty() && !country.isEmpty()) verdicts[digest] = country;
        }
        return verdicts;
    }

    void GroupsRepo::SetCountryVerdicts(int gid, const QHash<QByteArray, QString> &verdicts) const {
        QJsonObject saved;
        for (auto it = verdicts.begin(); it != verdicts.end(); ++it) saved[QString::fromLatin1(it.key().toBase64())] = it.value();
        if (saved.isEmpty()) db.exec("DELETE FROM sub_country_verdicts WHERE gid = ?", gid);
        else db.exec("INSERT OR REPLACE INTO sub_country_verdicts (gid, verdicts_json) VALUES (?, ?)", gid, textOf(saved));
    }
}
