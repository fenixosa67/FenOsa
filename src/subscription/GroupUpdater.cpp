// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/GroupUpdater.h"

#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/routing/GroupRoute.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineEvents.h"
#include "include/schedule/JobClock.h"
#include "include/subscription/DocumentImport.h"
#include "include/subscription/ProviderRouting.h"
#include "include/subscription/ServerIntake.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QMutexLocker>

namespace Subscription {
    namespace {
        std::shared_ptr<Configs::Group> groupNamed(int gid) { return Configs::dataManager->groupsRepo->GetGroup(gid); }

        // Nothing for a group that was deleted or put away since.
        std::shared_ptr<Configs::Group> activeGroup(int gid) {
            const auto group = groupNamed(gid);
            return group == nullptr || group->archive ? nullptr : group;
        }

        QList<std::shared_ptr<Configs::Group>> activeSubscriptions() {
            QList<std::shared_ptr<Configs::Group>> subscriptions;
            for (const int gid : Configs::dataManager->groupsRepo->GetGroupsTabOrder()) {
                if (const auto group = activeGroup(gid); group != nullptr && !group->url.isEmpty()) subscriptions << group;
            }
            return subscriptions;
        }
    }

    GroupUpdater *updater() {
        static auto *const instance = new GroupUpdater;
        return instance;
    }

    void GroupUpdater::SetUrlTester(Tester tester) {
        const QMutexLocker locker(&mutex);
        urlTester = std::move(tester);
    }

    void GroupUpdater::SetCountryTester(Tester tester) {
        const QMutexLocker locker(&mutex);
        countryTester = std::move(tester);
    }

    // ---- Updates ----

    void GroupUpdater::queueUpdate(int gid, Surface surface, const Finish &finish, bool ofAll) {
        waiters.insert(gid, {});
        if (ofAll) ++leftOfAll;
        // This stays if the update throws something.
        const auto outcome = std::make_shared<UpdateOutcome>(UpdateOutcome::failed(gid, UpdateOutcome::Failure::Internal, QStringLiteral("The update failed unexpectedly.")));
        const auto update = [=, this] {
            emit refreshStateChanged(gid);
            *outcome = GroupRefresh(gid, surface, testsFor(gid, surface != Surface::Log)).run();
            emit asyncUpdateCallback(gid);
        };
        const auto end = [=, this] {
            QMutexLocker locker(&mutex);
            // Whoever asks from now on gets an update of their own.
            const auto waiting = waiters.take(gid);
            if (ofAll) --leftOfAll;
            locker.unlock();
            // The profile notifications arrive while IsBusy is still true.
            // Always publish the idle transition, including errors and exceptions.
            emit refreshStateChanged(gid);
            for (const auto &done : waiting) JobQueue::attempt([&] { done(*outcome); });
        };
        jobs.add({update, finish, end});
    }

    void GroupUpdater::RefreshGroup(int gid, const Finish &finish, Surface surface) {
        QMutexLocker locker(&mutex);
        if (!isQueued(gid)) {
            queueUpdate(gid, surface, finish);
            return;
        }
        locker.unlock();
        const auto group = groupNamed(gid);
        LogForUser(QObject::tr("Subscription update already queued: %1").arg(group == nullptr ? QString::number(gid) : group->name));
        if (finish) finish();
    }

    void GroupUpdater::RefreshWithOutcome(int gid, Surface surface, const OutcomeFinish &done) {
        const QMutexLocker locker(&mutex);
        if (!isQueued(gid)) queueUpdate(gid, surface, {});
        if (done) waiters[gid] << done;
    }

    bool GroupUpdater::IsBusy(int gid) {
        const QMutexLocker locker(&mutex);
        return isQueued(gid);
    }

    bool GroupUpdater::IsIdle() { return jobs.idle(); }

    // ---- Updates by the clock ----

    // A failed try counts too: an address that is dead must not be asked again and again.
    qint64 GroupUpdater::nextRunOf(const Configs::Group &group, const AutoUpdatePlan &plan) const {
        return Fenosa::Schedule::nextRun({group.sub_last_update, attempts.value(group.id, 0)}, plan.interval, QDateTime::currentSecsSinceEpoch());
    }

    qint64 GroupUpdater::NextAutoUpdate() const {
        std::optional<qint64> next;
        for (const auto &group : activeSubscriptions()) {
            const auto plan = ResolveAutoUpdate(*group);
            if (plan.interval <= 0) continue;
            const auto run = nextRunOf(*group, plan);
            next = std::min(run, next.value_or(run));
        }
        return next.value_or(-1);
    }

    void GroupUpdater::CheckAutoUpdate(bool startup) {
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        for (const auto &group : activeSubscriptions()) {
            const int gid = group->id;
            const auto &options = group->sub_options;
            const auto plan = ResolveAutoUpdate(*group);
            const bool due = plan.interval > 0 && nextRunOf(*group, plan) <= now;
            const bool onStart = startup && options.refresh_on_start && !attempts.contains(gid);
            const bool test = startup && options.ping_on_start;
            if (!due && !onStart && !(test && IsBusy(gid))) {
                if (test) testSaved(gid);
                continue;
            }
            attempts[gid] = now;
            // The test waits for the update, unless that brings a test of its own.
            RefreshWithOutcome(gid, Surface::Log, [this, gid, test, testsItself = options.url_test](const UpdateOutcome &outcome) {
                if (test && !(outcome.ok() && testsItself)) testSaved(gid);
            });
        }
    }

    void GroupUpdater::testSaved(int gid) {
        const auto group = activeGroup(gid);
        if (group == nullptr || !group->sub_options.ping_on_start) return;
        QMutexLocker locker(&mutex);
        const auto test = urlTester;
        locker.unlock();
        const auto servers = GroupCleanup(group).servers();
        if (test && !servers.isEmpty()) test(servers, false, [] {});
    }

    // ---- Tests after an update ----

    // What follows a test goes through the queue, so that it never meets another job in the group.
    GroupRefresh::Tests GroupUpdater::testsFor(int gid, bool interactive) {
        const QMutexLocker locker(&mutex);
        GroupRefresh::Tests tests;
        if (countryTester) {
            tests.countries = [=, this, test = countryTester](const QList<int> &servers) {
                test(servers, interactive, [=, this] { jobs.add({[=, this] { afterCountryTest(gid, interactive); }}); });
            };
        }
        if (urlTester) {
            tests.latencies = [=, this, test = urlTester](const QList<int> &servers) {
                const auto since = QDateTime::currentSecsSinceEpoch();
                test(servers, interactive, [=, this] { jobs.add({[=, this] { afterUrlTest(gid, since); }}); });
            };
        }
        return tests;
    }

    void GroupUpdater::afterCountryTest(int gid, bool interactive) {
        const auto group = activeGroup(gid);
        if (group == nullptr) return;
        GroupCleanup cleanup(group);
        if (const ImportFilter filter(group->sub_options); filter.countries().active()) {
            const auto unknown = cleanup.applyCountries(filter.countries(), Configs::dataManager->groupsRepo->CountryVerdicts(gid), true);
            auto text = cleanup.account();
            if (!unknown.isEmpty()) {
                text += QLatin1Char('\n') + QObject::tr("%1 profiles without a test result were kept; the next update tests them again.").arg(unknown.size());
            }
            if (!text.isEmpty()) LogForUser(QStringLiteral("<<<<<<<< ") + QObject::tr("After the country test of %1:").arg(group->name) + text);
            cleanup.reconnect();
            Engine::EngineEvents::SubscriptionGroupChanged(gid, cleanup.deleted());
            Engine::EngineEvents::SubscriptionFinished(-1, true);
        }
        if (!group->sub_options.url_test) return;
        if (const auto test = testsFor(gid, interactive).latencies) test(cleanup.servers());
    }

    void GroupUpdater::afterUrlTest(int gid, qint64 testedSince) {
        const auto group = activeGroup(gid);
        if (group == nullptr) return;
        const auto options = group->sub_options;
        if (!options.url_test || (!options.remove_unavailable && !options.sort_by_latency)) return;

        GroupCleanup cleanup(group);
        if (options.remove_unavailable) cleanup.removeUnavailable(testedSince);
        if (options.sort_by_latency) {
            group->SortProfiles({GroupSortMethod::ByLatency, false});
            Configs::dataManager->groupsRepo->Save(group);
        }
        if (const auto text = cleanup.account(); !text.isEmpty()) {
            LogForUser(QStringLiteral("<<<<<<<< ") + QObject::tr("After the URL test of %1:").arg(group->name) + text);
        }
        Engine::EngineEvents::SubscriptionGroupChanged(gid, cleanup.deleted());
        Engine::EngineEvents::SubscriptionFinished(-1, true);
    }

    // ---- New subscriptions and imports ----

    void GroupUpdater::SubscribeUrl(const QString &url, const Finish &finish, const QString &name) {
        const auto subscribe = [=, this, address = url.trimmed(), label = name.trimmed()] {
            const auto group = Configs::GroupsRepo::NewGroup();
            group->name = label.isEmpty() ? QStringLiteral("Подписка") : label;
            group->url = address;
            // The group stays even if nothing can be loaded: its settings are where that is put right.
            if (!Configs::dataManager->groupsRepo->AddGroup(group)) {
                if (finish) finish();
                return;
            }
            Engine::EngineEvents::SubscriptionNewGroup(group->id);
            const QMutexLocker locker(&mutex);
            queueUpdate(group->id, Surface::Report, finish);
        };
        jobs.add({subscribe});
    }

    void GroupUpdater::LoadProviderRules(int gid) {
        const auto group = groupNamed(gid);
        if (group == nullptr || !group->import_sub_route || group->url.isEmpty()) return;
        const auto url = group->url;
        const auto identity = ResolveIdentity(group.get());
        runOnNewThread([gid, url, identity] {
            const auto routing = AskForRouting(url, identity);
            if (routing.isEmpty()) return;
            runOnUiThread([gid, url, routing] {
                const auto current = groupNamed(gid);
                if (current != nullptr && current->url == url && current->import_sub_route) Routing::ImportForGroup(gid, routing);
            });
        });
    }

    void GroupUpdater::queueImport(int gid, const std::function<UpdateOutcome()> &work, const OutcomeFinish &done) {
        const auto outcome = std::make_shared<UpdateOutcome>(UpdateOutcome::failed(gid, UpdateOutcome::Failure::Internal, QStringLiteral("The import failed unexpectedly.")));
        const auto import = [=, this] {
            *outcome = gid >= 0 && groupNamed(gid) == nullptr ? UpdateOutcome::groupGone(gid) : work();
            emit asyncUpdateCallback(gid);
        };
        jobs.add({import, [=] {
                      if (done) done(*outcome);
                  }});
    }

    namespace {
        // For a caller who wants to know only that it is over.
        GroupUpdater::OutcomeFinish withoutOutcome(const GroupUpdater::Finish &finish) {
            if (!finish) return {};
            return [finish](const UpdateOutcome &) { finish(); };
        }
    }

    void GroupUpdater::ImportUrlTo(int gid, const QString &url, const OutcomeFinish &done) {
        queueImport(gid, [gid, address = url.trimmed()] { return ImportFrom(address, gid, true); }, done);
    }

    void GroupUpdater::ImportTextTo(int gid, const QString &text, const OutcomeFinish &done) {
        queueImport(gid, [gid, body = text.toUtf8()] { return ImportDocuments(gid, {{.body = body}}, true); }, done);
    }

    void GroupUpdater::ImportFiles(const QList<ImportFile> &files, const Finish &finish) {
        if (files.isEmpty()) return;
        QList<NamedDocument> documents;
        for (const auto &file : files) documents.append({file.text.trimmed().toUtf8(), file.name.trimmed()});
        queueImport(-1, [documents] { return ImportDocuments(-1, documents, false); }, withoutOutcome(finish));
    }
}
