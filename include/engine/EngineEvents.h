// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

namespace Engine {
    // What the engine tells whoever is interested: windows, the tray and the control API. Any thread may announce something with the
    // static functions; an object of the main thread hears of it there.
    class EngineEvents : public QObject {
        Q_OBJECT

    public:
        static EngineEvents *instance();

        // --- Subscriptions and imports
        static void SubscriptionNewGroup(int groupId) { emit instance()->subscriptionNewGroup(groupId); }
        static void SubscriptionFinished(int importedCount, bool quiet) { emit instance()->subscriptionFinished(importedCount, quiet); }
        static void SubscriptionGroupChanged(int groupId, const QList<int> &disturbedProfileIds) {
            emit instance()->subscriptionGroupChanged(groupId, disturbedProfileIds);
        }
        static void SubscriptionReplacedRunning(int profileId) { emit instance()->subscriptionReplacedRunning(profileId); }

        // --- Saved data, whoever has changed it
        static void GroupsChanged() { emit instance()->groupsChanged(); }
        static void GroupOrderChanged(const QList<int> &groupIds) { emit instance()->groupOrderChanged(groupIds); }
        static void ProfilesChanged(const QList<int> &profileIds) { emit instance()->profilesChanged(profileIds); }
        static void ProfilesRemoved(const QList<int> &profileIds) { emit instance()->profilesRemoved(profileIds); }
        static void RoutesChanged() { emit instance()->routesChanged(); }
        static void SettingsChanged(const QStringList &keys) { emit instance()->settingsChanged(keys); }

        // --- The connection
        static void RoutingRestartNeeded() { emit instance()->routingRestartNeeded(); }
        static void ExtraCoreExited() { emit instance()->extraCoreExited(); }

    signals:
        void subscriptionNewGroup(int groupId);
        void subscriptionFinished(int importedCount, bool quiet); // the count is below 0 if nobody has counted
        void subscriptionGroupChanged(int groupId, const QList<int> &disturbedProfileIds);
        // An update has changed the running profile or put this one in its place, so the connection was ended.
        void subscriptionReplacedRunning(int profileId);

        void groupsChanged();
        void groupOrderChanged(const QList<int> &groupIds);
        void profilesChanged(const QList<int> &profileIds); // new ones too
        void profilesRemoved(const QList<int> &profileIds);
        void routesChanged();
        void settingsChanged(const QStringList &keys); // by their names in the database

        void routingRestartNeeded(); // the routing profile in use is not the one that the connection was made with
        void extraCoreExited();

    private:
        EngineEvents() = default;
    };
}
