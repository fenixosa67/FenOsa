// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/ProfilesRepo.h"

#include "include/base/Log.h"
#include "include/base/UserLog.h"
#include "include/configs/common/OutboundFactory.h"
#include "include/configs/outbounds/tailscale.h"
#include "include/database/DatabaseManager.h"
#include "include/database/EntityIds.h"
#include "include/database/GroupsRepo.h"
#include "include/engine/Lifecycle.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QSemaphore>

#include <tuple>

namespace Configs {
    namespace {
        using Profiles = QList<std::shared_ptr<Profile>>;

        // The number is last, where an UPDATE needs it. valuesOfProfile, the statements and objectOf keep to this order.
        const std::string ProfileColumnNames = "type, name, gid, latency, latency_at, dl_speed, ul_speed, test_country, ip_out, outbound_json, "
                                               "traffic_dl, traffic_up, endpoint_json, id";
        const std::string SelectProfile = "SELECT " + ProfileColumnNames + " FROM profiles WHERE id ";
        const std::string UpdateProfile = "UPDATE profiles SET type = ?, name = ?, gid = ?, latency = ?, latency_at = ?, dl_speed = ?, ul_speed = ?, "
                                          "test_country = ?, ip_out = ?, outbound_json = ?, traffic_dl = ?, traffic_up = ?, endpoint_json = ?, "
                                          "updated_at = strftime('%s', 'now') WHERE id = ?";

        QByteArray compactOf(const QJsonObject &json) { return QJsonDocument(json).toJson(QJsonDocument::Compact); }

        auto valuesOfProfile(const Profile &profile) {
            const auto *settings = profile.outbound.get();
            return std::tuple(profile.type, settings ? settings->name : QString(), profile.gid, profile.latency, profile.latency_at,
                              profile.dl_speed, profile.ul_speed, profile.test_country, profile.ip_out,
                              compactOf(settings ? profile.outbound->saved() : QJsonObject()), profile.traffic_downlink,
                              profile.traffic_uplink, compactOf(profile.endpoint.ToJson()), profile.id);
        }

        void setNumber(Profile &profile, int id) {
            profile.id = id;
            if (profile.outbound) profile.outbound->profile_id = id;
        }

        // Those that have been added.
        Profiles savedOnes(const Profiles &profiles) {
            Profiles saved;
            for (const auto &profile : profiles)
                if (profile && profile->id >= 0) saved << profile;
            return saved;
        }

        int groupOrCurrent(int gid) { return gid < 0 ? Settings().current_group : gid; }
    }

    ProfilesRepo::ProfilesRepo(Database &database) : db(database) {
        db.ensureTable("profiles", {{"id", "INTEGER PRIMARY KEY"},
                                    {"type", "TEXT NOT NULL"},
                                    {"name", "TEXT"},
                                    {"gid", "INTEGER NOT NULL DEFAULT 0"},
                                    {"latency", "INTEGER NOT NULL DEFAULT 0"},
                                    {"dl_speed", "TEXT"},
                                    {"ul_speed", "TEXT"},
                                    {"test_country", "TEXT"},
                                    {"ip_out", "TEXT"},
                                    {"outbound_json", "TEXT NOT NULL"},
                                    {"traffic_dl", "INTEGER NOT NULL DEFAULT 0"},
                                    {"traffic_up", "INTEGER NOT NULL DEFAULT 0"},
                                    {"endpoint_json", "TEXT NOT NULL DEFAULT '{}'"},
                                    {"latency_at", "INTEGER NOT NULL DEFAULT 0"},
                                    {"created_at", "INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))"},
                                    {"updated_at", "INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))"}},
                       "FOREIGN KEY(gid) REFERENCES groups(id) ON DELETE CASCADE");
        for (const std::string column : {"name", "type"}) db.exec("CREATE INDEX IF NOT EXISTS idx_profiles_" + column + " ON profiles(" + column + ")");
        writer.setMaxThreadCount(1); // so that they are written in their order
        writer.setExpiryTimeout(-1);
    }

    ProfilesRepo::~ProfilesRepo() {
        writer.waitForDone();
    }

    std::shared_ptr<Profile> ProfilesRepo::NewProfile(const QString &type) {
        return std::make_shared<Profile>(NewOutboundByType(type), type);
    }

    // A row of ProfileColumnNames. Under the lock.
    std::shared_ptr<Profile> ProfilesRepo::objectOf(SQLite::Statement &row) const {
        const int id = row.getColumn(13).getInt();
        if (auto known = live.find(id)) return known;
        auto profile = NewProfile(TextOf(row, 0));
        profile->name = TextOf(row, 1);
        profile->gid = row.getColumn(2).getInt();
        profile->latency = row.getColumn(3).getInt();
        profile->latency_at = row.getColumn(4).getInt64();
        profile->dl_speed = TextOf(row, 5);
        profile->ul_speed = TextOf(row, 6);
        profile->test_country = TextOf(row, 7);
        profile->ip_out = TextOf(row, 8);
        profile->traffic_downlink = row.getColumn(10).getInt64();
        profile->traffic_uplink = row.getColumn(11).getInt64();
        profile->endpoint = EndpointSource::FromJson(QJsonDocument::fromJson(row.getColumn(12).getText()).object());
        setNumber(*profile, id);
        if (const auto settings = QJsonDocument::fromJson(row.getColumn(9).getText()); profile->outbound && settings.isObject()) {
            profile->outbound->readSaved(settings.object());
            profile->name = profile->outbound->name;
        }
        live.add(id, profile);
        return profile;
    }

    bool ProfilesRepo::AddProfile(const std::shared_ptr<Profile> &profile, int gid) {
        if (!profile || profile->id >= 0 || !AddProfileBatch({profile}, gid)) return false;
        RepositionLater({profile}, SortInput::Membership);
        return true;
    }

    bool ProfilesRepo::AddProfileBatch(const QList<std::shared_ptr<Profile>> &profiles, int gid) {
        gid = groupOrCurrent(gid);
        Profiles added;
        for (const auto &profile : profiles)
            if (profile && profile->id < 0) added << profile;
        const auto group = dataManager->groupsRepo->GetGroup(gid);
        if (group == nullptr) return false;
        if (added.isEmpty()) return true;
        const auto first = TakeIds(db, "profile_last_id", static_cast<int>(added.size()));
        if (!first) return false;

        QList<int> ids;
        for (const auto &profile : added) {
            setNumber(*profile, *first + static_cast<int>(ids.size()));
            profile->gid = gid;
            ids << profile->id;
        }
        QMutexLocker locker(&mutex);
        // A group is deleted under this lock too, so if it is there now, it stays until the rows are written.
        const bool written = dataManager->groupsRepo->GetGroup(gid) != nullptr && db.transaction("new profiles", [&] {
            db.insertRows("INSERT INTO profiles (" + ProfileColumnNames + ")", added, [](const auto &profile) { return valuesOfProfile(*profile); });
            return true;
        });
        if (!written) {
            for (const auto &profile : added) setNumber(*profile, -1);
            return false;
        }
        for (const auto &profile : added) live.add(profile->id, profile);
        ++revision;
        locker.unlock();

        group->AddProfileBatch(ids);
        dataManager->groupsRepo->Save(group);
        return true;
    }

    std::shared_ptr<Profile> ProfilesRepo::GetProfile(int id) const {
        const QMutexLocker locker(&mutex);
        if (auto known = live.find(id)) return known;
        const auto row = db.query(SelectProfile + "= ?", id);
        return row && row->executeStep() ? objectOf(*row) : nullptr;
    }

    std::shared_ptr<Profile> ProfilesRepo::GetProfileByName(const QString &name) const {
        const auto row = db.query("SELECT id FROM profiles WHERE name = ? LIMIT 1", name);
        return row && row->executeStep() ? GetProfile(row->getColumn(0).getInt()) : nullptr;
    }

    QList<std::shared_ptr<Profile>> ProfilesRepo::GetProfileBatch(const QList<int> &ids) const {
        QHash<int, std::shared_ptr<Profile>> found;
        QList<int> unread;
        const QMutexLocker locker(&mutex);
        for (const int id : ids) {
            if (auto known = live.find(id)) found.insert(id, known);
            else unread << id;
        }
        try {
            db.readByIds(SelectProfile + "IN ", unread, [&](SQLite::Statement &row) {
                const auto profile = objectOf(row);
                found.insert(profile->id, profile);
            });
        } catch (const std::exception &e) {
            NotifyError("reading profiles", e);
        }
        Profiles profiles;
        for (const int id : ids)
            if (const auto profile = found.constFind(id); profile != found.cend()) profiles << *profile;
        return profiles;
    }

    QList<ProfilesRepo::Brief> ProfilesRepo::GetProfileBriefs(const QList<int> &ids) const {
        QHash<int, Brief> found;
        QList<int> unread;
        const QMutexLocker locker(&mutex);
        for (const int id : ids) {
            if (const auto known = live.find(id)) {
                found.insert(id, {id, known->gid, known->outbound ? known->outbound->name : known->name, known->type, known->latency,
                                  known->dl_speed, known->ul_speed});
            } else {
                unread << id;
            }
        }
        try {
            db.readByIds("SELECT id, gid, name, type, latency, dl_speed, ul_speed FROM profiles WHERE id IN ", unread, [&](SQLite::Statement &row) {
                const int id = row.getColumn(0).getInt();
                found.insert(id, {id, row.getColumn(1).getInt(), TextOf(row, 2), TextOf(row, 3), row.getColumn(4).getInt(), TextOf(row, 5), TextOf(row, 6)});
            });
        } catch (const std::exception &e) {
            NotifyError("reading the list of profiles", e);
        }
        QList<Brief> briefs;
        for (const int id : ids)
            if (const auto brief = found.constFind(id); brief != found.cend()) briefs << *brief;
        return briefs;
    }

    QList<int> ProfilesRepo::idsFrom(SQLite::Statement &rows) const {
        QList<int> ids;
        while (rows.executeStep()) ids << rows.getColumn(0).getInt();
        return ids;
    }

    QList<int> ProfilesRepo::GetAllProfileIds() const {
        const auto rows = db.query("SELECT id FROM profiles ORDER BY id");
        return rows ? idsFrom(*rows) : QList<int>();
    }

    QList<int> ProfilesRepo::GetProfileIdsByType(const QString &type) const {
        const auto rows = db.query("SELECT id FROM profiles WHERE type = ? ORDER BY id", type);
        return rows ? idsFrom(*rows) : QList<int>();
    }

    std::optional<QHash<int, int>> ProfilesRepo::GetLatencies(const QList<int> &ids) const {
        QHash<int, int> latencies;
        QList<int> unread;
        const QMutexLocker locker(&mutex);
        for (const int id : ids) {
            if (const auto known = live.find(id)) latencies.insert(id, known->latency);
            else unread << id;
        }
        try {
            db.readByIds("SELECT id, latency FROM profiles WHERE id IN ", unread,
                         [&](SQLite::Statement &row) { latencies.insert(row.getColumn(0).getInt(), row.getColumn(1).getInt()); });
        } catch (const std::exception &e) {
            NotifyError("reading latencies", e);
            return std::nullopt;
        }
        return latencies;
    }

    std::optional<QSet<int>> ProfilesRepo::MissingIds(const QSet<int> &ids) const {
        const QMutexLocker locker(&mutex);
        auto missing = ids;
        missing.removeIf([this](int id) { return live.find(id) != nullptr; });
        try {
            db.readByIds("SELECT id FROM profiles WHERE id IN ", missing.values(), [&](SQLite::Statement &row) { missing.remove(row.getColumn(0).getInt()); });
        } catch (const std::exception &e) {
            NotifyError("looking for profiles", e);
            return std::nullopt;
        }
        return missing;
    }

    bool ProfilesRepo::BatchDeleteProfiles(QList<int> &ids, bool stopRunning, bool interactive, QList<HopReference> *clearedHops) {
        if (const int running = Engine::Lifecycle::ResumeTargetId(); ids.contains(running)) {
            if (stopRunning) Engine::Lifecycle::StopRunningProfile(false, true, false, interactive);
            else ids.removeAll(running);
        }
        if (ids.isEmpty()) return true;

        QSet<int> found;
        QSet<int> groups;
        for (const auto &brief : GetProfileBriefs(ids)) {
            found.insert(brief.id);
            groups.insert(brief.gid);
        }
        const bool deleted = DeleteAndForget([&](QList<int> &deletedIds) {
            deletedIds = found.values();
            return db.transaction("deleting profiles", [&] {
                db.deleteByIds("profiles", "id", ids);
                return true;
            });
        });
        if (!deleted) return false; // then the groups keep them too
        for (const int gid : groups) {
            if (const auto group = dataManager->groupsRepo->GetGroup(gid)) {
                group->RemoveProfileBatch(ids);
                dataManager->groupsRepo->Save(group);
            } else {
                LogForUser(QStringLiteral("Could not find group with id %1; its profiles were deleted anyway").arg(gid));
            }
        }
        const auto cleared = dataManager->groupsRepo->ClearHopReferences(found);
        if (clearedHops != nullptr) *clearedHops = cleared;
        return true;
    }

    bool ProfilesRepo::DeleteAndForget(const std::function<bool(QList<int> &deletedIds)> &deleteRows) {
        QList<int> deleted;
        QMutexLocker locker(&mutex);
        if (!deleteRows(deleted)) return false;
        for (const int id : deleted) live.remove(id);
        ++revision;
        locker.unlock();
        RemoveTailscaleState(deleted); // folders on the disk, which take longer
        return true;
    }

    bool ProfilesRepo::Save(const std::shared_ptr<Profile> &profile) {
        if (!profile || profile->id < 0) return false;
        const auto values = valuesOfProfile(*profile);
        QMutexLocker locker(&mutex);
        const int changed = std::apply([this](const auto &...value) { return db.exec(UpdateProfile, value...); }, values);
        if (changed > 0) {
            live.add(profile->id, profile);
            ++revision;
            return true;
        }
        locker.unlock();
        if (changed == 0) LOG_DEBUG(QStringLiteral("Profile %1 was deleted; not saving it").arg(profile->id));
        return false;
    }

    void ProfilesRepo::SaveBatch(const QList<std::shared_ptr<Profile>> &profiles) {
        const auto wanted = savedOnes(profiles);
        if (wanted.isEmpty()) return;
        writer.start([this, wanted] {
            QList<decltype(valuesOfProfile(*wanted.first()))> rows; // takes a while for many, so before the lock
            for (const auto &profile : wanted) rows << valuesOfProfile(*profile);
            Profiles written;
            QMutexLocker locker(&mutex);
            const bool done = db.transaction("saving profiles", [&] {
                const auto statement = db.queryThrow(UpdateProfile);
                for (qsizetype i = 0; i < rows.size(); ++i) {
                    const int changed = std::apply([&](const auto &...value) { return Database::execAgain(*statement, value...); }, rows[i]);
                    if (changed > 0) written << wanted[i];
                }
                db.countWrites(static_cast<int>(wanted.size()));
                return true;
            });
            if (!done) return;
            for (const auto &profile : written) live.add(profile->id, profile);
            if (!written.isEmpty()) ++revision;
            locker.unlock();
            if (const auto skipped = wanted.size() - written.size(); skipped > 0) LOG_DEBUG(QStringLiteral("SaveBatch skipped %1 deleted profiles").arg(skipped));
        });
    }

    void ProfilesRepo::SaveColumns(const QList<std::shared_ptr<Profile>> &profiles, ProfileColumns columns) {
        const auto wanted = savedOnes(profiles);
        if (wanted.isEmpty() || !columns) return;
        // Every column is in the statement, and one that is not wanted gets itself.
        struct Results {
            std::optional<int> latency;
            std::optional<qint64> latencyAt;
            std::optional<QString> exitIp, country, download, upload;
        };
        QList<Results> results;
        for (const auto &profile : wanted) {
            Results now;
            if (columns & ProfileColumn::Latency) now = {profile->latency, profile->latency_at};
            if (columns & ProfileColumn::ExitIp) now.exitIp = profile->ip_out, now.country = profile->test_country;
            if (columns & ProfileColumn::Speed) now.download = profile->dl_speed, now.upload = profile->ul_speed;
            results << now;
        }
        // The profiles stay alive until their results are written, because GetLatencies looks at them first.
        writer.start([this, wanted, results] {
            int written = 0;
            const bool done = db.transaction("saving test results", [&] {
                const auto statement = db.queryThrow("UPDATE profiles SET latency = COALESCE(?, latency), latency_at = COALESCE(?, latency_at), "
                                                     "ip_out = COALESCE(?, ip_out), test_country = COALESCE(?, test_country), "
                                                     "dl_speed = COALESCE(?, dl_speed), ul_speed = COALESCE(?, ul_speed), "
                                                     "updated_at = strftime('%s', 'now') WHERE id = ?");
                for (qsizetype i = 0; i < wanted.size(); ++i) {
                    const auto &now = results[i];
                    written += Database::execAgain(*statement, now.latency, now.latencyAt, now.exitIp, now.country, now.download, now.upload,
                                                   wanted[i]->id);
                }
                db.countWrites(static_cast<int>(wanted.size()));
                return true;
            });
            if (done && written > 0) ++revision;
        });
    }

    void ProfilesRepo::SaveTraffic(const QList<std::shared_ptr<Profile>> &profiles) {
        QList<std::tuple<qint64, qint64, int>> traffic;
        for (const auto &profile : savedOnes(profiles)) traffic.append({profile->traffic_downlink, profile->traffic_uplink, profile->id});
        if (traffic.isEmpty()) return;
        writer.start([this, traffic] {
            db.transaction("saving traffic", [&] {
                const auto statement = db.queryThrow("UPDATE profiles SET traffic_dl = ?, traffic_up = ? WHERE id = ?");
                for (const auto &[download, upload, id] : traffic) Database::execAgain(*statement, download, upload, id);
                db.countWrites(static_cast<int>(traffic.size()));
                return true;
            });
        });
    }

    bool ProfilesRepo::WaitForWrites(int timeoutMs) {
        const auto reached = std::make_shared<QSemaphore>(); // shared, since the queue may come to it after the wait has ended
        writer.start([reached] { reached->release(); });
        return reached->tryAcquire(1, timeoutMs);
    }
}
