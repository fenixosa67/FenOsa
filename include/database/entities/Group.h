// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/GroupSort.h"
#include "include/database/entities/SubscriptionOptions.h"

#include <QList>
#include <QMutex>
#include <QSet>
#include <QString>

#include <functional>
#include <utility>

namespace Configs {
    // What a sort by test result, by traffic or by type looks at. Saved as numbers: new values go to the end.
    enum class testBy : int { latency, dlSpeed, ulSpeed, ipOut };
    enum class trafficBy : int { total, dl, ul };
    enum class typeBy : int { byType, bySecurity };

    // What has changed about profiles, so that only a group whose sort looks at it is sorted again.
    enum class SortInput { Membership, Config, TestResult, Traffic };

    // A subscription, or a collection of profiles made by hand.
    class Group {
    public:
        int id = -1;
        QString name;
        bool archive = false;

        // Empty for a collection made by hand.
        QString url;
        QString info; // the header about the traffic as it came
        SubUserInfo sub_info;
        qint64 sub_last_update = 0;
        SubscriptionOptions sub_options;
        bool skip_auto_update = false;
        bool auto_clear_unavailable = false;

        // The way of its connections: through these profiles first and last, by this set of routing rules; -1 for none of its own.
        int front_proxy_id = -1;
        int landing_proxy_id = -1;
        int route_id = -1;
        bool import_sub_route = false; // keeps the rules that come with the subscription; RouteProfile::source_gid names this group

        // The members. While the group keeps itself sorted, in that order.
        QList<int> profiles;
        // The order made by hand, or by the subscription. It stays here while a sort is on, to come back to; members that it
        // does not name go last.
        QList<int> custom_order;
        // These come first whatever the sort. They keep their places in the two lists above for when they are not pinned any more.
        QList<int> pinned;
        GroupSortAction sort; // Raw: the order made by hand
        testBy test_sort_by = testBy::latency;
        trafficBy traffic_sort_by = trafficBy::total;
        typeBy type_sort_by = typeBy::byType;

        [[nodiscard]] QList<int> Profiles() const;
        // As the list shows them: the pinned ones, then the others by the sort or by the order made by hand.
        [[nodiscard]] QList<int> DisplayedProfiles() const;
        [[nodiscard]] bool HasProfile(int profile) const;

        // Those that are members already keep their places.
        void AddProfileBatch(const QList<int> &added);
        void RemoveProfileBatch(const QList<int> &removed);

        [[nodiscard]] int PinnedCount() const;
        [[nodiscard]] bool IsPinned(int profile) const;
        // They join the end of the pinned ones, in the order shown. True when one of them was not pinned before.
        bool PinProfiles(const QList<int> &chosen);
        // Returns those that were pinned.
        QList<int> UnpinProfiles(const QList<int> &chosen);
        // Moves a shown row above or below another one (the number of rows stands for the end); next to a pinned row it becomes
        // pinned. In between the others the order shown becomes the order made by hand, and a sort ends. The new row, or -1.
        int MoveProfile(int from, int target, bool below);
        // Drops what is not a member, or is named twice, from the pinned ones and the order made by hand. True when there was any.
        bool NormalizePins();

        // By number the order never changes once set, so only the other sorts have to be kept up.
        [[nodiscard]] bool KeepsSorted() const { return SortReads(SortInput::Membership); }
        [[nodiscard]] bool SortReads(SortInput input) const;
        void SetSort(GroupSortAction action);
        // Ends the sort and brings back the order from before it.
        void RestoreOriginalOrder();

        // These read the profiles, so they are not for the thread of the window. True when the order has changed.
        bool SortProfiles(GroupSortAction action); // and stays sorted this way
        bool Resort();
        bool Reposition(const QList<int> &changed); // when only these profiles have changed

        // Makes this the group's own order, as an update of a subscription does. Those that are not named go to the end.
        void Arrange(const QList<int> &order);

    private:
        friend class GroupSorter;
        mutable QMutex mutex; // for the three lists of profiles and `sort`

        // Without the lock.
        [[nodiscard]] QList<int> arranged() const;
        [[nodiscard]] QList<int> shown() const;
    };
}
