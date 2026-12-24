// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/entities/Group.h"

#include <QMutexLocker>

#include <algorithm>

namespace Configs {
    namespace {
        QSet<int> setOf(const QList<int> &list) { return {list.begin(), list.end()}; }

        // Every member once, those that `order` names first and in its order.
        QList<int> arrangedBy(const QList<int> &order, const QList<int> &members) {
            auto left = setOf(members);
            QList<int> all;
            all.reserve(left.size());
            for (const auto *list : {&order, &members})
                for (const int profile : *list)
                    if (left.remove(profile)) all << profile;
            return all;
        }

        // What of the list is a member, each once.
        QList<int> onlyMembers(const QList<int> &list, const QList<int> &members) {
            auto left = setOf(members);
            QList<int> kept;
            for (const int profile : list)
                if (left.remove(profile)) kept << profile;
            return kept;
        }

        bool looksAt(GroupSortMethod::GroupSortMethod method, SortInput input) {
            using namespace GroupSortMethod;
            if (method == Raw || method == ById) return false;
            if (input == SortInput::Membership) return true;
            if (method == ByTestResult || method == ByLatency) return input == SortInput::TestResult;
            if (method == ByTraffic) return input == SortInput::Traffic;
            return input == SortInput::Config;
        }
    }

    bool Group::SortReads(SortInput input) const {
        return looksAt(sort.method, input);
    }

    QList<int> Group::arranged() const {
        return arrangedBy(KeepsSorted() ? QList<int>() : custom_order, profiles);
    }

    QList<int> Group::shown() const {
        return arrangedBy(onlyMembers(pinned, profiles), arranged());
    }

    QList<int> Group::Profiles() const {
        const QMutexLocker locker(&mutex);
        return profiles;
    }

    QList<int> Group::DisplayedProfiles() const {
        const QMutexLocker locker(&mutex);
        return shown();
    }

    bool Group::HasProfile(int profile) const {
        const QMutexLocker locker(&mutex);
        return profiles.contains(profile);
    }

    void Group::AddProfileBatch(const QList<int> &added) {
        const QMutexLocker locker(&mutex);
        const auto before = setOf(profiles);
        for (const int profile : added)
            if (!before.contains(profile)) profiles << profile;
    }

    void Group::RemoveProfileBatch(const QList<int> &removed) {
        const auto leaving = setOf(removed);
        const QMutexLocker locker(&mutex);
        for (auto *list : {&profiles, &custom_order, &pinned}) list->removeIf([&leaving](int profile) { return leaving.contains(profile); });
    }

    int Group::PinnedCount() const {
        const QMutexLocker locker(&mutex);
        return static_cast<int>(onlyMembers(pinned, profiles).size());
    }

    bool Group::IsPinned(int profile) const {
        const QMutexLocker locker(&mutex);
        return pinned.contains(profile);
    }

    bool Group::PinProfiles(const QList<int> &chosen) {
        const auto wanted = setOf(chosen);
        const QMutexLocker locker(&mutex);
        const auto before = pinned.size();
        for (const int profile : shown())
            if (wanted.contains(profile) && !pinned.contains(profile)) pinned << profile;
        return pinned.size() > before;
    }

    QList<int> Group::UnpinProfiles(const QList<int> &chosen) {
        const auto wanted = setOf(chosen);
        const QMutexLocker locker(&mutex);
        QList<int> unpinned;
        pinned.removeIf([&](int profile) {
            if (!wanted.contains(profile)) return false;
            unpinned << profile;
            return true;
        });
        return unpinned;
    }

    int Group::MoveProfile(int from, int target, bool below) {
        const QMutexLocker locker(&mutex);
        auto rows = shown();
        const auto count = static_cast<int>(rows.size());
        if (from < 0 || from >= count || target < 0 || target > count) return -1;
        const auto pins = static_cast<int>(onlyMembers(pinned, profiles).size());
        const bool wasPinned = from < pins;
        const bool becomesPinned = target < pins;

        // The row is taken out first, which moves up all that follow it.
        int to = target + (below && target < count ? 1 : 0);
        if (to > from) --to;
        if (to == from && wasPinned == becomesPinned) return -1;
        rows.move(from, to);
        pinned = rows.first(pins + int(becomesPinned) - int(wasPinned));
        if (becomesPinned && KeepsSorted()) return to; // the others stay sorted

        // Those that are not pinned take each other's places in the order made by hand, and the pinned ones keep theirs.
        auto order = arranged();
        const auto fixed = setOf(pinned);
        auto next = rows.cbegin() + pinned.size();
        for (int &profile : order)
            if (!fixed.contains(profile)) profile = *next++;
        profiles = order;
        custom_order = order;
        sort = {};
        return to;
    }

    bool Group::NormalizePins() {
        const QMutexLocker locker(&mutex);
        bool dropped = false;
        for (auto *list : {&pinned, &custom_order}) {
            const auto kept = onlyMembers(*list, profiles);
            dropped |= kept.size() < list->size();
            *list = kept;
        }
        return dropped;
    }

    void Group::Arrange(const QList<int> &order) {
        const QMutexLocker locker(&mutex);
        profiles = arrangedBy(order, profiles);
        custom_order = profiles;
        pinned = onlyMembers(pinned, profiles);
    }

    void Group::SetSort(GroupSortAction action) {
        const QMutexLocker locker(&mutex);
        if (!KeepsSorted() && looksAt(action.method, SortInput::Membership)) {
            custom_order = arranged();
            profiles = custom_order; // where rows with equal values stay
        }
        sort = action;
    }

    void Group::RestoreOriginalOrder() {
        const QMutexLocker locker(&mutex);
        // Those that came while the sort was on go last, in the order in which they were added.
        auto members = profiles;
        std::ranges::sort(members);
        profiles = arrangedBy(custom_order, members);
        custom_order = profiles;
        sort = {};
    }
}
