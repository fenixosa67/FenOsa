// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/Database.h"
#include "include/database/entities/Group.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMutex>
#include <QSet>
#include <QString>

#include <atomic>
#include <functional>
#include <map>
#include <memory>

namespace Configs {
    class Profile;

    enum class HopRole { Front, Landing };

    // A group that sends its connections through a profile, first or last.
    struct HopReference {
        int groupId = -1;
        QString groupName;
        HopRole role = HopRole::Front;
        int profileId = -1;
    };

    // The groups: subscriptions and collections made by hand. Once read, a group stays in memory, so everybody shares one object.
    class GroupsRepo {
    public:
        explicit GroupsRepo(Database &database);

        // Has no number until it is added.
        [[nodiscard]] static std::shared_ptr<Group> NewGroup();

        // The new group gets the last tab.
        bool AddGroup(const std::shared_ptr<Group> &group);

        std::shared_ptr<Group> GetGroup(int id) const;
        std::shared_ptr<Group> CurrentGroup() const; // the one that the settings name
        QList<int> GetAllGroupIds() const;

        // Both return false for a group that was deleted, and do not bring it back. SaveView writes only what the list of profiles
        // looks like: its columns and where it is scrolled to.
        bool Save(const std::shared_ptr<Group> &group);

        // With its profiles; other groups stop going through them. False when nothing could be deleted.
        bool DeleteGroup(int id);

        QList<int> GetGroupsTabOrder() const;
        void SetGroupsTabOrder(const QList<int> &order);

        QList<HopReference> HopReferences(const QSet<int> &profileIds, int exceptGroup = -1) const;
        // Returns those it cleared. Takes the lock of the groups.
        QList<HopReference> ClearHopReferences(const QSet<int> &deletedProfileIds);

        // What the country filter of a subscription found out about servers, by the digest of their settings. It keeps an update from
        // adding and testing again what was removed before.
        QHash<QByteArray, QString> CountryVerdicts(int gid) const;
        void SetCountryVerdicts(int gid, const QHash<QByteArray, QString> &verdicts) const;

        // Changes with everything written, on any thread.
        quint64 Revision() const { return revision.load(); }

    private:
        Database &db;
        mutable QMutex mutex;
        mutable std::map<int, std::shared_ptr<Group>> groups;
        QSet<int> deleted; // their numbers never come back
        std::atomic<quint64> revision{0};

        void openTables();
        std::shared_ptr<Group> read(int id) const;
        bool write(const Group &group) const;
        bool saveWith(const std::shared_ptr<Group> &group, const std::function<bool()> &write);
    };

    // For a few changed profiles; only a group whose sorting looks at `input` is touched.
    void RepositionLater(const QHash<int, QList<int>> &changedByGroup, SortInput input);
    void RepositionLater(const QList<std::shared_ptr<Profile>> &profiles, SortInput input);
}
