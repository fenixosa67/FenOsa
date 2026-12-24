// FenOsa · 2026-12-23 · GPL-3.0
#include "include/base/Threads.h"
#include "include/configs/EndpointOverride.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/Profile.h"
#include "include/engine/EngineEvents.h"

#include <QMutex>

#include <algorithm>
#include <bit>
#include <tuple>
#include <utility>

namespace Configs {
    namespace {
        // A group as it was when its sorting began. The profiles are read without its lock, so it may change meanwhile.
        struct Snapshot {
            QList<int> profiles;
            QList<int> pinned;
            GroupSortAction sort;
            testBy test;
            trafficBy traffic;
            typeBy type;
            bool neverArranged = false;

            // Under the lock of the group.
            explicit Snapshot(const Group &group)
                : profiles(group.profiles), pinned(group.pinned), sort(group.sort), test(group.test_sort_by), traffic(group.traffic_sort_by),
                  type(group.type_sort_by), neverArranged(group.custom_order.isEmpty()) {}

            bool operator==(const Snapshot &) const = default;
        };

        // The value of a profile that a sort compares. What the sort does not look at is equal for all.
        struct SortValue {
            bool lost = false; // the profile could not be read
            int level = 0;
            double number = 0;
            QString text;
        };

        // Servers that do not answer come after those that do, and those never measured after them.
        double latencyOrder(int latency) {
            constexpr double unavailable = 99999;
            constexpr double unknown = 100000;
            if (latency == 0 || latency == kLatencyInconclusive) return unknown;
            return latency < 0 ? unavailable : latency;
        }

        SortValue valueOf(const std::shared_ptr<Profile> &profile, const Snapshot &group) {
            SortValue value;
            if (profile == nullptr || profile->outbound == nullptr) {
                value.lost = true;
                return value;
            }
            const auto byType = [&] {
                if (group.type != typeBy::bySecurity || !dataManager->settingsRepo->show_config_security) {
                    value.text = profile->outbound->typeName();
                    return;
                }
                const auto security = profile->outbound->effectiveSecurity();
                value.level = static_cast<int>(security.level);
                value.text = security.transport + security.label;
            };
            const auto byTest = [&](testBy test) {
                switch (test) {
                    case testBy::latency: value.number = latencyOrder(profile->latency); break;
                    case testBy::dlSpeed: value.number = BitsPerSecond(profile->dl_speed); break;
                    case testBy::ulSpeed: value.number = BitsPerSecond(profile->ul_speed); break;
                    case testBy::ipOut: value.text = profile->ip_out; break;
                }
            };
            switch (group.sort.method) {
                case GroupSortMethod::ByType:
                case GroupSortMethod::BySecurity: byType(); break;
                case GroupSortMethod::ByName: value.text = profile->outbound->name; break;
                case GroupSortMethod::ByAddress: value.text = DisplayEffectiveAddress(profile); break;
                case GroupSortMethod::ByLatency: byTest(testBy::latency); break;
                case GroupSortMethod::ByTestResult: byTest(group.test); break;
                case GroupSortMethod::ByTraffic:
                    if (group.traffic != trafficBy::ul) value.number += static_cast<double>(profile->traffic_downlink);
                    if (group.traffic != trafficBy::dl) value.number += static_cast<double>(profile->traffic_uplink);
                    break;
                default: break;
            }
            return value;
        }

        // The values of the profiles, read when needed.
        class SortValues {
        public:
            explicit SortValues(const Snapshot &group) : group(group) {}

            void read(const QList<int> &profiles) {
                QList<int> unread;
                for (const int profile : profiles)
                    if (!values.contains(profile)) unread << profile;
                if (unread.isEmpty()) return;
                for (const auto &profile : dataManager->profilesRepo->GetProfileBatch(unread)) values.insert(profile->id, valueOf(profile, group));
                for (const int profile : unread)
                    if (!values.contains(profile)) values.insert(profile, valueOf(nullptr, group));
            }

            // Lost ones go last in both directions.
            bool before(int a, int b) {
                read({a, b});
                const auto &first = *values.constFind(a);
                const auto &second = *values.constFind(b);
                if (first.lost != second.lost) return second.lost;
                return group.sort.descending ? less(second, first) : less(first, second);
            }

        private:
            const Snapshot &group;
            QHash<int, SortValue> values;

            static bool less(const SortValue &a, const SortValue &b) {
                return std::tie(a.level, a.number, a.text) < std::tie(b.level, b.number, b.text);
            }
        };

        // Rows with equal values stay as they were.
        QList<int> sortedAll(const Snapshot &group) {
            SortValues values(group);
            values.read(group.profiles);
            auto order = group.profiles;
            std::ranges::stable_sort(order, [&values](int a, int b) { return values.before(a, b); });
            return order;
        }

        // The others are in order, so each of the changed ones only has to find its place among them.
        QList<int> sortedAfter(const Snapshot &group, const QSet<int> &changed) {
            const auto &rows = group.profiles;
            const auto count = rows.size();
            QList<qsizetype> places;
            for (qsizetype row = 0; row < count; ++row)
                if (changed.contains(rows[row])) places << row;
            if (places.isEmpty()) return rows;

            // Finding a place reads some log2(count) profiles one by one; when that comes to as many as there are, all at once is
            // faster. Older versions kept the pinned ones out of the order, so there all have to find their places once.
            const auto readsForOne = std::bit_width(static_cast<quint64>(count)) + 4;
            if (places.size() * readsForOne >= count || (group.neverArranged && !group.pinned.isEmpty())) return sortedAll(group);

            SortValues values(group);
            QList<int> nearby;
            for (const auto row : places)
                for (auto near = std::max<qsizetype>(row - 1, 0); near <= std::min(row + 1, count - 1); ++near) nearby << rows[near];
            values.read(nearby);
            const bool stillSorted = std::ranges::none_of(places, [&](qsizetype row) {
                return (row > 0 && values.before(rows[row], rows[row - 1])) || (row + 1 < count && values.before(rows[row + 1], rows[row]));
            });
            if (stillSorted) return rows;

            auto order = rows;
            order.removeIf([&changed](int profile) { return changed.contains(profile); });
            for (const auto row : places) {
                const int profile = rows[row];
                order.insert(std::upper_bound(order.cbegin(), order.cend(), profile, [&values](int a, int b) { return values.before(a, b); }), profile);
            }
            return order;
        }

    }

    class GroupSorter {
    public:
        // Sorts a group by its own rule. When it changes meanwhile this starts again, but not for ever: whoever changed it asks for
        // a sort too.
        static bool sort(Group &group, const std::function<QList<int>(const Snapshot &)> &sorted) {
            for (int attempt = 0; attempt < 3; ++attempt) {
                QMutexLocker locker(&group.mutex);
                if (!group.KeepsSorted()) return false;
                const Snapshot before(group);
                locker.unlock();
                const auto order = sorted(before);
                locker.relock();
                if (Snapshot(group) != before) continue;
                // A group sorted by a version that did not keep the order made by hand gets the one in which its profiles were added.
                if (before.neverArranged) {
                    group.custom_order = order;
                    std::ranges::sort(group.custom_order);
                }
                group.profiles = order;
                return before.neverArranged || order != before.profiles;
            }
            return false;
        }
    };

    namespace {
        // What waits for the one thread that sorts. More requests for a group that is waiting become one.
        class SortQueue {
        public:
            void add(int group, const QList<int> &changed, bool all) {
                const QMutexLocker locker(&lock);
                auto &job = waiting[group];
                job.all |= all;
                for (const int profile : changed) job.changed.insert(profile);
                if (!std::exchange(working, true)) runOnNewThread([this] { work(); });
            }

        private:
            struct Job {
                QSet<int> changed;
                bool all = false;
            };

            QMutex lock;
            QHash<int, Job> waiting;
            bool working = false;

            QHash<int, Job> take() {
                const QMutexLocker locker(&lock);
                working = !waiting.isEmpty();
                return std::exchange(waiting, {});
            }

            void work() {
                for (auto jobs = take(); !jobs.isEmpty(); jobs = take()) {
                    QList<int> sorted;
                    for (auto job = jobs.cbegin(); job != jobs.cend(); ++job) {
                        const auto group = dataManager->groupsRepo->GetGroup(job.key());
                        if (group == nullptr) continue;
                        const bool moved = job->all ? group->Resort() : group->Reposition(job->changed.values());
                        if (moved) dataManager->groupsRepo->Save(group);
                        if (moved || job->all) sorted << job.key();
                    }
                    if (!sorted.isEmpty()) Engine::EngineEvents::GroupOrderChanged(sorted);
                }
            }
        };

        void sortLater(int id, SortInput input, const QList<int> &changed, bool all) {
            static auto &queue = *new SortQueue; // never destroyed: its thread may still work while the program ends
            if (dataManager == nullptr || dataManager->groupsRepo == nullptr) return;
            const auto group = dataManager->groupsRepo->GetGroup(id);
            if (group != nullptr && group->SortReads(input)) queue.add(id, changed, all);
        }
    }

    bool Group::Resort() {
        return GroupSorter::sort(*this, sortedAll);
    }

    bool Group::Reposition(const QList<int> &changed) {
        if (changed.isEmpty()) return false;
        const QSet<int> some(changed.begin(), changed.end());
        return GroupSorter::sort(*this, [&some](const Snapshot &before) { return sortedAfter(before, some); });
    }

    bool Group::SortProfiles(GroupSortAction action) {
        SetSort(action);
        return Resort();
    }

    void RepositionLater(const QHash<int, QList<int>> &changedByGroup, SortInput input) {
        for (auto it = changedByGroup.begin(); it != changedByGroup.end(); ++it) sortLater(it.key(), input, it.value(), false);
    }

    void RepositionLater(const QList<std::shared_ptr<Profile>> &profiles, SortInput input) {
        QHash<int, QList<int>> changed;
        for (const auto &profile : profiles)
            if (profile != nullptr) changed[profile->gid] << profile->id;
        RepositionLater(changed, input);
    }
}
