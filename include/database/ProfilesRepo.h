// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/Database.h"
#include "include/database/LiveObjects.h"
#include "include/database/entities/Profile.h"

#include <QFlags>
#include <QHash>
#include <QList>
#include <QMutex>
#include <QSet>
#include <QString>
#include <QThreadPool>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace Configs {
    struct HopReference;

    // What a test finds out about a profile.
    enum class ProfileColumn {
        Latency = 1, // with its time
        ExitIp = 2,  // with its country
        Speed = 4,   // both ways
    };
    Q_DECLARE_FLAGS(ProfileColumns, ProfileColumn)

    // The profiles of all groups. There can be very many, so only those in use are kept in memory; everybody shares one object for
    // each. Any thread may call this. Its lock comes before those of the groups.
    class ProfilesRepo {
    public:
        // What a list shows of a profile.
        struct Brief {
            int id = -1;
            int gid = -1;
            QString name;
            QString type;
            int latency = 0;
            QString dlSpeed;
            QString ulSpeed;
        };

        explicit ProfilesRepo(Database &database);
        ~ProfilesRepo();
        ProfilesRepo(const ProfilesRepo &) = delete;
        ProfilesRepo &operator=(const ProfilesRepo &) = delete;

        // Has no number until it is added.
        [[nodiscard]] static std::shared_ptr<Profile> NewProfile(const QString &type);

        // Also put them into the group, by default the one that the window shows. False when that group is gone or nothing could be
        // written. The second one skips those that were added before.
        bool AddProfile(const std::shared_ptr<Profile> &profile, int gid = -1);
        bool AddProfileBatch(const QList<std::shared_ptr<Profile>> &profiles, int gid = -1);

        std::shared_ptr<Profile> GetProfile(int id) const;
        std::shared_ptr<Profile> GetProfileByName(const QString &name) const;
        // In the order of `ids`, without those that do not exist.
        QList<std::shared_ptr<Profile>> GetProfileBatch(const QList<int> &ids) const;
        QList<Brief> GetProfileBriefs(const QList<int> &ids) const;

        QList<int> GetAllProfileIds() const;
        QList<int> GetProfileIdsByType(const QString &type) const;

        // These know results that are still to be written. Nothing after a failure, which the user is told about.
        std::optional<QHash<int, int>> GetLatencies(const QList<int> &ids) const;
        std::optional<QSet<int>> MissingIds(const QSet<int> &ids) const;

        // Deletes them, takes them out of their groups and stops groups going through them. The one in use is stopped first, or
        // spared: then it leaves `ids`. False when nothing could be deleted.
        bool BatchDeleteProfiles(QList<int> &ids, bool stopRunning = false, bool interactive = true, QList<HopReference> *clearedHops = nullptr);
        // For who deletes the rows in its own way: `deleteRows` works under the lock and names what it deleted.
        bool DeleteAndForget(const std::function<bool(QList<int> &deletedIds)> &deleteRows);

        // False for a profile that was deleted; it does not come back.
        bool Save(const std::shared_ptr<Profile> &profile);

        // These only wait in a queue, and are written one after another in the background. Deleted profiles are skipped. SaveBatch
        // writes the values that it finds then, the others those of now.
        void SaveBatch(const QList<std::shared_ptr<Profile>> &profiles);
        void SaveColumns(const QList<std::shared_ptr<Profile>> &profiles, ProfileColumns columns);
        void SaveTraffic(const QList<std::shared_ptr<Profile>> &profiles);
        // Until all that waits now is written. False when it takes longer.
        bool WaitForWrites(int timeoutMs);

        // Changes with everything written but the traffic, on any thread.
        quint64 Revision() const { return revision.load(); }

    private:
        Database &db;
        mutable QMutex mutex;
        mutable LiveObjects<Profile> live;
        std::atomic<quint64> revision{0};
        QThreadPool writer; // one thread. The last member: it has to stop first

        std::shared_ptr<Profile> objectOf(SQLite::Statement &row) const;
        QList<int> idsFrom(SQLite::Statement &rows) const;
    };
}

Q_DECLARE_OPERATORS_FOR_FLAGS(Configs::ProfileColumns)
