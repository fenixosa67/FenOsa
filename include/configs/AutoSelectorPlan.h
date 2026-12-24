// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <memory>

#include <QHash>
#include <QList>
#include <QString>

namespace Configs {
    class Profile;

    // Which servers of its groups an auto selector works with.
    struct AutoSelectorPlan {
        // Everybody who may take part, best first, as many as are remembered. With tiers, tier by tier.
        QList<int> pool;
        // Those of them that the core gets.
        QList<int> build;
        // Only with tiers: which one each server belongs to. The number after the last stands for none.
        QHash<int, int> tierOf;
        // Some of the chosen have never been measured, and others had to stay out for them: measure first.
        bool needsRanking = false;
        QString error;
    };

    // Works from any thread and leaves the profile as it is.
    AutoSelectorPlan PlanAutoSelector(const std::shared_ptr<Profile> &profile);

    // The same; when nothing has to be measured first, the servers are ranked anew for the next time.
    AutoSelectorPlan PlanAndRerankAutoSelector(const std::shared_ptr<Profile> &profile);

    // Ranks the servers by their measurements and saves the result. Those in `untrusted` count as never
    // measured.
    QList<int> RerankAutoSelectorPool(const std::shared_ptr<Profile> &profile, const QList<int> &untrusted = {});

    // The same, and tells whether another start would pay: the core would lose a server it has, or get
    // one that is known to work.
    bool RerankAutoSelectorPoolBuildChanged(const std::shared_ptr<Profile> &profile, QList<int> *ranked);

    // Puts these servers at the end, so that the next start tries the others first.
    void DemoteAutoSelectorMembers(const std::shared_ptr<Profile> &profile, const AutoSelectorPlan &plan, const QList<int> &members);

    // The servers without a measurement that still counts, along with `stale`. `working` receives how
    // many of the others work.
    QList<int> AutoSelectorUnmeasuredCandidates(const std::shared_ptr<Profile> &profile, const QList<int> &stale = {}, int *working = nullptr);

    // For how many seconds the last measurement of this server counts.
    int AutoSelectorResultValidity(const Profile &server);

    // Measured not long ago, with a latency the selector accepts.
    bool AutoSelectorMemberWorks(const std::shared_ptr<Profile> &profile, const std::shared_ptr<Profile> &member);

    // So many working servers are enough to start with, the rest can be measured afterwards.
    int AutoSelectorStartQuorum(const std::shared_ptr<Profile> &profile);

    // The selector that a started profile is, or that its chain leads through.
    std::shared_ptr<Profile> RunningSelectorOf(const std::shared_ptr<Profile> &profile);

    // All servers of the selector come from this group, and so are measured through its first proxy too.
    bool SelectorDrawsOnlyFrom(const std::shared_ptr<Profile> &selector, int groupId);

    // The started selector reaches its servers through others. What they measure by themselves says
    // nothing about that.
    bool SelectorBehindHops(const std::shared_ptr<Profile> &profile);
} // namespace Configs
