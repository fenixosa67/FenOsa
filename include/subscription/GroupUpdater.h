// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/subscription/AutoUpdate.h"
#include "include/subscription/GroupRefresh.h"
#include "include/subscription/JobQueue.h"

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QStringList>

namespace Subscription {
    struct ImportFile {
        QString text;
        // Without the folder and the extension; empty for a text that is not from a file.
        QString name;
    };

    // Everything that brings servers in: updates and imports. They run one after another in the background, in the order in which
    // they were asked for.
    class GroupUpdater : public QObject {
        Q_OBJECT

    public:
        // These are called in the background when the job is over, whether it went well or not.
        using Finish = std::function<void()>;
        using OutcomeFinish = std::function<void(const UpdateOutcome &)>;

        // Tests servers for an update, and has to return at once. interactive: the user has started the update.
        using Tester = std::function<void(const QList<int> &servers, bool interactive, const Finish &done)>;
        void SetUrlTester(Tester tester);
        // Finds out the countries where servers exit, for the rules about countries.
        void SetCountryTester(Tester tester);

        // Updates a subscription. If it is waiting for an update or being updated already, `finish` is called at once.
        void RefreshGroup(int gid, const Finish &finish = {}, Surface surface = Surface::Log);
        // The same, but `done` waits for the update that there is already.
        void RefreshWithOutcome(int gid, Surface surface, const OutcomeFinish &done);

        // Whether the subscription is waiting for an update or being updated.
        [[nodiscard]] bool IsBusy(int gid);
        // Whether there is no work at all.
        [[nodiscard]] bool IsIdle();

        // Starts the updates that are due. startup: the program has just started, and some subscriptions want more then.
        // This and the next one are for the interface thread.
        void CheckAutoUpdate(bool startup = false);
        // When the next one is due, in Unix seconds; -1 for never.
        [[nodiscard]] qint64 NextAutoUpdate() const;

        // Makes a new group for the subscription and loads it.
        void SubscribeUrl(const QString &url, const Finish &finish = {}, const QString &name = {});
        // Only the routing rules of a subscription, for a group that has just begun to want them.
        void LoadProviderRules(int gid);

        // Tells the user what went wrong. The servers go to the group for own servers.
        void ImportFiles(const QList<ImportFile> &files, const Finish &finish = {});
        // Imports without any window.
        void ImportTextTo(int gid, const QString &text, const OutcomeFinish &done);
        void ImportUrlTo(int gid, const QString &url, const OutcomeFinish &done);

    signals:
        void refreshStateChanged(int gid);
        // A job about this group is over, -1 for the group that the main window shows.
        void asyncUpdateCallback(int gid);

    private:
        // These two need the lock.
        [[nodiscard]] bool isQueued(int gid) const { return waiters.contains(gid); }
        void queueUpdate(int gid, Surface surface, const Finish &finish, bool ofAll = false);

        void queueImport(int gid, const std::function<UpdateOutcome()> &work, const OutcomeFinish &done);
        GroupRefresh::Tests testsFor(int gid, bool interactive);
        void afterCountryTest(int gid, bool interactive);
        void afterUrlTest(int gid, qint64 testedSince);
        void testSaved(int gid);
        [[nodiscard]] qint64 nextRunOf(const Configs::Group &group, const AutoUpdatePlan &plan) const;

        JobQueue jobs;

        QMutex mutex;
        // The groups with an update in the queue, and who waits for its end.
        QHash<int, QList<OutcomeFinish>> waiters;
        int leftOfAll = 0; // updates that RefreshAll has started
        Tester urlTester;
        Tester countryTester;

        // When updates were last tried. Not saved, so that after a restart a failing subscription is tried once more.
        QHash<int, qint64> attempts;
    };

    GroupUpdater *updater();
}
