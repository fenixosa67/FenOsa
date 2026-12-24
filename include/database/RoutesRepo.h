// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/Database.h"
#include "include/database/LiveObjects.h"
#include "include/database/entities/RouteProfile.h"

#include <QList>
#include <QMutex>
#include <QSet>
#include <QString>

#include <atomic>
#include <memory>
#include <optional>
#include <string>

namespace Configs {
    // The routing profiles with their rules. Everybody who has the same one open shares one object.
    class RoutesRepo {
    public:
        explicit RoutesRepo(Database &database);

        // Has no number until it is added.
        [[nodiscard]] static std::shared_ptr<RouteProfile> NewRouteProfile();

        // The new one goes to the end of the list.
        bool AddRouteProfile(const std::shared_ptr<RouteProfile> &route);
        // False for one that was never added.
        bool Save(const std::shared_ptr<RouteProfile> &route);

        // Groups that used a deleted profile go back to the common one, a subscription stops bringing it again, and when it was the
        // chosen one, the first of the others is chosen.
        void DeleteRouteProfile(int id) { DeleteRouteProfiles({id}); }
        void DeleteRouteProfiles(const QList<int> &ids);

        std::shared_ptr<RouteProfile> GetRouteProfile(int id) const;
        // Both in the order that the user has given them.
        QList<int> GetAllRouteProfileIds() const;
        QList<std::shared_ptr<RouteProfile>> GetAllRouteProfiles() const;
        // Those not named come after the others. True when the order is another one now.
        bool SetRouteProfilesOrder(const QList<int> &ids);

        // Without reading the rules.
        bool HasRouteProfile(int id) const;
        std::optional<RouteDns> GetCustomDns(int id) const; // none: it uses the common DNS settings
        QList<int> OwnedBy(int gid) const; // those that the subscription of this group brings

        // Changes with everything written, on any thread.
        quint64 Revision() const { return revision.load(); }

    private:
        Database &db;
        mutable QMutex mutex;
        mutable LiveObjects<RouteProfile> live;
        std::atomic<quint64> revision{0};

        void openTables() const;
        // The next two under the lock.
        QList<std::shared_ptr<RouteProfile>> read(const std::string &condition = {}) const;
        bool write(const RouteProfile &route) const;
        void letGoOf(const QSet<int> &deleted, const QSet<int> &sources);
    };
}
