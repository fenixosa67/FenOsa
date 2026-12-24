// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/AutoSelectorPlan.h"

#include <algorithm>
#include <optional>

#include <QDateTime>
#include <QObject>
#include <QRegularExpression>
#include <QSet>

#include "include/base/Json.h"
#include "include/configs/build/Lookup.h"
#include "include/configs/common/Protocols.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"

namespace Configs {
    using namespace Qt::StringLiterals;
    using ProfilePtr = std::shared_ptr<Profile>;

    namespace {
        QSet<int> setOf(const QList<int> &ids) { return {ids.begin(), ids.end()}; }

        // ---- who may take part

        // Accepts every name when it is empty and none when it is broken.
        struct NamePattern {
            QRegularExpression pattern;

            NamePattern() = default;
            explicit NamePattern(const QString &text) : pattern(text, QRegularExpression::CaseInsensitiveOption) {}

            [[nodiscard]] bool accepts(const QString &name) const {
                return pattern.pattern().isEmpty() || (pattern.isValid() && pattern.match(name).hasMatch());
            }
        };

        // What the user wants of the servers.
        class Wishes {
        public:
            explicit Wishes(const autoSelector &settings) {
                // Typed by hand: a broken pattern must not leave the selector without servers.
                if (const NamePattern name(settings.nameFilter); name.pattern.isValid() && !settings.nameFilter.trimmed().isEmpty()) name_ = name;
                for (const auto part: QStringTokenizer(settings.countryFilter, u',')) {
                    auto code = part.trimmed();
                    const bool isUnwanted = code.startsWith(u'!');
                    if (isUnwanted) code = code.sliced(1).trimmed();
                    if (!code.isEmpty()) (isUnwanted ? unwanted_ : wanted_).insert(code.toString().toUpper());
                }
                if (!settings.Prioritized()) return;
                for (const auto &tier: settings.tiers) tiers_.append({tier.gid, NamePattern(tier.nameFilter.trimmed())});
            }

            [[nodiscard]] bool accepts(const Profile &server) const {
                return name_.accepts(server.outbound->shownName()) && acceptsCountry(server.test_country.trimmed().toUpper());
            }

            [[nodiscard]] bool hasTiers() const { return !tiers_.isEmpty(); }

            [[nodiscard]] int tierOf(const Profile &server) const {
                const auto name = server.outbound->shownName();
                const auto isMatching = [&](const Tier &tier) { return (tier.groupId < 0 || tier.groupId == server.gid) && tier.name.accepts(name); };
                return static_cast<int>(std::ranges::find_if(tiers_, isMatching) - tiers_.begin());
            }

        private:
            struct Tier {
                int groupId;
                NamePattern name;
            };

            [[nodiscard]] bool acceptsCountry(const QString &country) const {
                if (wanted_.isEmpty() && unwanted_.isEmpty()) return true;
                // A server that was never checked may be anywhere, also in a country that is not wanted.
                return !country.isEmpty() && !unwanted_.contains(country) && (wanted_.isEmpty() || wanted_.contains(country));
            }

            NamePattern name_;
            QSet<QString> wanted_, unwanted_;
            QList<Tier> tiers_;
        };

        // The proxies that a group puts before and after each of its servers.
        class Surroundings {
        public:
            explicit Surroundings(const Group &group) : landing_(proxy(group.landing_proxy_id)), front_(proxy(group.front_proxy_id)) {}

            // One server that does not fit would spoil the configuration for all.
            [[nodiscard]] bool canHold(Server &server) const {
                if (server.traits().isWholeXrayConfig) {
                    // It connects by itself, and only sing-box can follow it.
                    return front_ == nullptr && (landing_ == nullptr || !(Building::RunsOnXray(landing_) || landing_->outbound->traits().isProgram));
                }
                bool isOnXray = false;
                int changes = 0;
                const auto pass = [&](Server &hop) {
                    if (hop.traits().isOnXray != isOnXray) ++changes;
                    isOnXray = hop.traits().isOnXray;
                };
                if (landing_ != nullptr) pass(*landing_->outbound);
                pass(server);
                if (front_ != nullptr) pass(*front_->outbound);
                return changes <= 2; // to Xray and back
            }

        private:
            static ProfilePtr proxy(int id) { return id >= 0 ? dataManager->profilesRepo->GetProfile(id) : nullptr; }

            const ProfilePtr landing_, front_;
        };

        bool isSuitable(const Profile &server) {
            if (server.outbound->traits().isProgram || server.type == "tailscale"_L1) return false;
            if (Protocols::Is(server.type, Protocols::Composite) || Protocols::Is(server.type, Protocols::VpnEndpoint)) return false;
            const auto *custom = server.Custom();
            if (custom == nullptr) return server.type != "custom"_L1;
            const bool isServer = custom->type == Custom::CustomOutbound || custom->type == Custom::CustomXrayOutbound || custom->type == Custom::CustomXrayFullConfig;
            return isServer && !QString2QJsonObject(custom->config).isEmpty();
        }

        // ---- how good they are

        // The latency from the last measurement, below zero when it failed, 0 when it is too old to count.
        int knownLatency(const Profile &server, qint64 now) {
            if (!server.HasLatencyResult() || server.latency_at <= 0) return 0;
            return now - server.latency_at <= AutoSelectorResultValidity(server) ? server.latency : 0;
        }

        // From best to worst. A server nobody has tried may turn out better than one that is too slow.
        enum class Standing { Works, Unknown, Slow, Failed };

        // The core judges by the limit in the same way.
        Standing standingOf(int latency, const autoSelector &settings) {
            if (latency == 0) return Standing::Unknown;
            if (latency < 0) return Standing::Failed;
            return settings.maxRTTms > 0 && latency >= settings.maxRTTms ? Standing::Slow : Standing::Works;
        }

        // The servers that may take part, as they were when they were read. Measurements go on meanwhile,
        // and an order that changes while it is being sorted by would not end well.
        struct Candidates {
            QString error;
            QList<int> ids;
            QHash<int, int> latency;
            QHash<int, int> tierOf;

            void sortByLatency(QList<int> &list, const autoSelector &settings) const {
                std::ranges::stable_sort(list, {}, [&](int id) {
                    const int known = latency.value(id);
                    return std::pair(standingOf(known, settings), std::max(known, 0));
                });
            }
        };

        Candidates candidatesOf(const Profile &selector, const autoSelector &settings) {
            constexpr qsizetype readAtOnce = 512; // others wait for the database meanwhile
            const auto now = QDateTime::currentSecsSinceEpoch();
            const Wishes wishes(settings);
            Candidates found;
            QSet<int> seen{selector.id};
            bool hasGroup = false;
            for (const int groupId: settings.gids) {
                const auto group = dataManager->groupsRepo->GetGroup(groupId);
                if (group == nullptr) continue;
                hasGroup = true;
                const Surroundings surroundings(*group);
                QList<int> ids;
                for (const int id: group->DisplayedProfiles()) {
                    if (seen.contains(id)) continue;
                    seen.insert(id);
                    ids.append(id);
                }
                for (qsizetype start = 0; start < ids.size(); start += readAtOnce) {
                    const auto part = ids.mid(start, readAtOnce);
                    QHash<int, ProfilePtr> servers;
                    for (const auto &server: dataManager->profilesRepo->GetProfileBatch(part)) {
                        if (server != nullptr && server->outbound != nullptr) servers.insert(server->id, server);
                    }
                    for (const int id: part) {
                        const auto server = servers.value(id);
                        if (server == nullptr || !isSuitable(*server) || !wishes.accepts(*server) || !surroundings.canHold(*server->outbound)) continue;
                        found.ids.append(id);
                        found.latency.insert(id, knownLatency(*server, now));
                        if (wishes.hasTiers()) found.tierOf.insert(id, wishes.tierOf(*server));
                    }
                }
            }
            if (settings.gids.isEmpty()) found.error = QObject::tr("The automatic choice has no subscription to choose from.");
            else if (!hasGroup) found.error = QObject::tr("The subscription of the automatic choice no longer exists.");
            else if (found.ids.isEmpty()) found.error = QObject::tr("The automatic choice has no usable servers.");
            return found;
        }

        // ---- the choice

        // The saved order stays, as the core starts from it. New servers follow by their latency, and those
        // that no longer do go to the end.
        QList<int> inOrder(const Candidates &candidates, const autoSelector &settings) {
            auto added = setOf(candidates.ids);
            QList<int> order;
            for (const int id: settings.pool) {
                if (added.remove(id)) order.append(id);
            }
            QList<int> fresh;
            for (const int id: candidates.ids) {
                if (added.contains(id)) fresh.append(id);
            }
            candidates.sortByLatency(fresh, settings);
            order.append(fresh);
            std::ranges::stable_sort(order, {}, [&](int id) {
                // One that was not tried lately is no worse for it than those that work.
                return std::max(standingOf(candidates.latency.value(id), settings), Standing::Unknown);
            });
            return order;
        }

        // Shortens a list that is sorted by tiers. Half of the places is shared out evenly, so that a big
        // tier leaves something for the others; the rest goes to the first tiers.
        QList<int> shortened(const QList<int> &order, int places, const QHash<int, int> &tierOf) {
            if (order.size() <= places) return order;
            QList<QList<int>> tiers;
            int last = -1;
            for (const int id: order) {
                const int tier = tierOf.value(id, 0);
                if (tier != last) tiers.append(QList<int>());
                tiers.last().append(id);
                last = tier;
            }
            if (tiers.size() > places) tiers.resize(places);
            const auto share = std::max<qsizetype>(1, places / (2 * tiers.size()));
            qsizetype left = places;
            for (const auto &tier: std::as_const(tiers)) left -= std::min(tier.size(), share);
            QList<int> chosen;
            for (const auto &tier: std::as_const(tiers)) {
                const auto own = std::min(tier.size(), share);
                const auto extra = std::min(tier.size() - own, left);
                chosen.append(tier.first(own + extra));
                left -= extra;
            }
            return chosen;
        }

        AutoSelectorPlan planFrom(const Candidates &candidates, const autoSelector &settings) {
            if (!candidates.error.isEmpty()) return {.error = candidates.error};
            AutoSelectorPlan plan{.tierOf = candidates.tierOf};
            auto order = inOrder(candidates, settings);
            std::ranges::stable_sort(order, {}, [&](int id) { return plan.tierOf.value(id, 0); });
            plan.pool = shortened(order, autoSelector::kPoolCap, plan.tierOf);
            plan.build = shortened(plan.pool, settings.buildLimit, plan.tierOf);
            plan.needsRanking = plan.build.size() < plan.pool.size() &&
                                std::ranges::any_of(plan.build, [&](int id) { return candidates.latency.value(id) == 0; });
            return plan;
        }

        QList<int> saveRanking(const ProfilePtr &profile, const autoSelector &settings, const Candidates &candidates) {
            auto ranked = candidates.ids;
            candidates.sortByLatency(ranked, settings);
            ranked = ranked.first(std::min<qsizetype>(ranked.size(), autoSelector::kPoolCap));
            auto *selector = profile->AutoSelector();
            selector->pool = ranked;
            selector->poolRankedAt = QDateTime::currentSecsSinceEpoch();
            dataManager->profilesRepo->Save(profile);
            return ranked;
        }

        // The settings within their limits. A copy, since other threads may be reading the original.
        std::optional<autoSelector> settingsOf(const ProfilePtr &profile) {
            const auto *selector = profile != nullptr ? profile->AutoSelector() : nullptr;
            if (selector == nullptr) return {};
            std::optional<autoSelector> settings(std::in_place, *selector);
            settings->Normalize();
            return settings;
        }
    } // namespace

    AutoSelectorPlan PlanAutoSelector(const ProfilePtr &profile) {
        const auto settings = settingsOf(profile);
        if (!settings) return {.error = u"Profile is not an auto selector, data is corrupted"_s};
        return planFrom(candidatesOf(*profile, *settings), *settings);
    }

    AutoSelectorPlan PlanAndRerankAutoSelector(const ProfilePtr &profile) {
        const auto settings = settingsOf(profile);
        if (!settings) return PlanAutoSelector(profile);
        const auto candidates = candidatesOf(*profile, *settings);
        const auto plan = planFrom(candidates, *settings);
        if (plan.error.isEmpty() && !plan.needsRanking) saveRanking(profile, *settings, candidates);
        return plan;
    }

    QList<int> RerankAutoSelectorPool(const ProfilePtr &profile, const QList<int> &untrusted) {
        const auto settings = settingsOf(profile);
        if (!settings) return {};
        auto candidates = candidatesOf(*profile, *settings);
        for (const int id: untrusted) candidates.latency.remove(id);
        return saveRanking(profile, *settings, candidates);
    }

    bool RerankAutoSelectorPoolBuildChanged(const ProfilePtr &profile, QList<int> *ranked) {
        auto settings = settingsOf(profile);
        if (!settings) return false;
        const auto candidates = candidatesOf(*profile, *settings);
        settings->pool = saveRanking(profile, *settings, candidates);
        if (ranked != nullptr) *ranked = settings->pool;
        const auto plan = planFrom(candidates, *settings);
        if (!plan.error.isEmpty()) return false;

        const auto next = setOf(plan.build);
        const auto running = setOf(settings->lastBuilt);
        if (!next.contains(running)) return true;
        // A server that is missing for no known reason may have failed the check before the start.
        return std::ranges::any_of(next, [&](int id) {
            return !running.contains(id) && standingOf(candidates.latency.value(id), *settings) == Standing::Works;
        });
    }

    void DemoteAutoSelectorMembers(const ProfilePtr &profile, const AutoSelectorPlan &plan, const QList<int> &members) {
        auto *selector = profile != nullptr ? profile->AutoSelector() : nullptr;
        if (selector == nullptr || members.isEmpty() || !plan.error.isEmpty()) return;
        auto pool = plan.pool;
        std::ranges::stable_partition(pool, [late = setOf(members)](int id) { return !late.contains(id); });
        selector->pool = pool;
        dataManager->profilesRepo->Save(profile);
    }

    QList<int> AutoSelectorUnmeasuredCandidates(const ProfilePtr &profile, const QList<int> &stale, int *working) {
        if (working != nullptr) *working = 0;
        const auto settings = settingsOf(profile);
        if (!settings) return {};
        const auto candidates = candidatesOf(*profile, *settings);
        QList<int> unmeasured;
        for (const int id: candidates.ids) {
            const auto standing = standingOf(candidates.latency.value(id), *settings);
            if (standing == Standing::Unknown || stale.contains(id)) unmeasured.append(id);
            else if (standing == Standing::Works && working != nullptr) ++*working;
        }
        return unmeasured;
    }

    int AutoSelectorResultValidity(const Profile &server) {
        // One that did not answer gets another chance soon.
        return server.IsUnavailable() ? autoSelector::kFailureValiditySecs : autoSelector::kSuccessValiditySecs;
    }

    bool AutoSelectorMemberWorks(const ProfilePtr &profile, const ProfilePtr &member) {
        const auto *selector = profile != nullptr ? profile->AutoSelector() : nullptr;
        if (selector == nullptr || member == nullptr) return false;
        return standingOf(knownLatency(*member, QDateTime::currentSecsSinceEpoch()), *selector) == Standing::Works;
    }

    int AutoSelectorStartQuorum(const ProfilePtr &profile) {
        const auto settings = settingsOf(profile);
        return settings ? settings->ActiveSize() : 0;
    }

    ProfilePtr RunningSelectorOf(const ProfilePtr &profile) {
        return profile != nullptr && profile->type == "autoselector"_L1 ? profile : Building::SelectorInChain(profile);
    }

    bool SelectorDrawsOnlyFrom(const ProfilePtr &selector, int groupId) {
        const auto *settings = selector != nullptr ? selector->AutoSelector() : nullptr;
        return settings != nullptr && !settings->gids.isEmpty() && std::ranges::all_of(settings->gids, [groupId](int id) { return id == groupId; });
    }

    bool SelectorBehindHops(const ProfilePtr &profile) {
        const auto selector = RunningSelectorOf(profile);
        if (selector == nullptr) return false;
        if (const auto *chain = profile->Chain(); chain != nullptr && chain->list.first() != selector->id) return true;
        const auto group = dataManager->groupsRepo->GetGroup(profile->gid);
        return group != nullptr && group->front_proxy_id >= 0 && !SelectorDrawsOnlyFrom(selector, profile->gid);
    }
} // namespace Configs
