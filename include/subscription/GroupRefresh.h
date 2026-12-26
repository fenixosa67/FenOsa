// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/subscription/Download.h"
#include "include/subscription/GroupCleanup.h"
#include "include/subscription/GroupDiff.h"
#include "include/subscription/Outcome.h"
#include "include/subscription/ServerTwins.h"

#include <functional>
#include <memory>
#include <optional>

namespace Subscription {
    // Who gets to see what an update did, besides the log.
    enum class Surface {
        Log,    // nobody: it runs by itself
        Report, // the user, who has just added the subscription: only what went wrong
    };

    // Starts a test of these servers and returns at once.
    using StartTest = std::function<void(const QList<int> &servers)>;

    // One update of a group from its address. Blocks until the servers are in the group; the tests that the group wants
    // after it are only started.
    class GroupRefresh {
    public:
        // Either may be empty: then there is nobody to test.
        struct Tests {
            StartTest countries;
            StartTest latencies;
        };

        GroupRefresh(int gid, Surface surface, Tests tests);

        UpdateOutcome run();

    private:
        // The steps in their order. False: this was the last one, and `outcome` says why.
        bool load();
        bool worthTaking();
        bool makeRoom();
        bool takeServers();
        void settle();
        void announce();
        void startTests() const;
        void nameGroup() const;
        void takeRouting();

        void refusedByDevice();
        void notLoaded();
        bool nothingToTake(ImportReport report, const QString &error);
        void saveNotes() const;
        void show(const ImportReport &report) const;

        [[nodiscard]] bool passes(Configs::Profile &server, const QByteArray &content) const;
        void readSaved();
        void applyUpdates(const QList<ServerUpdate> &updates);
        void applyChanges(const GroupChanges &changes);
        void keepPlaces(QList<int> order) const;
        void reconnectUpdated() const;

        std::shared_ptr<Configs::Group> group;
        Surface surface;
        Tests tests;
        UpdateOutcome outcome;

        QString url;
        RequestIdentity identity;
        Download download;
        QHash<QString, ServerPtr> balanced;
        ServerTwins twins;
        bool wantsRouting = false;
        bool nameless = false; // the user has not given the group a name

        Configs::SubscriptionOptions options;
        std::optional<ImportFilter> filter;
        QHash<QByteArray, QString> verdicts; // where servers with such settings were found to exit
        std::optional<GroupCleanup> cleanup;

        QList<int> before;        // the group as it was, with what is not from the subscription
        QList<SavedServer> saved; // its servers that are compared with the new ones
        QSet<int> working;        // those of them that stay even if the subscription has them no more
        bool cleared = false;     // there was nothing left to compare

        QList<int> replaced;  // servers with new settings in the old row
        QSet<int> carriers;   // rows that only brought these settings
        QSet<int> kept;
        QList<int> untested;
        int updatedRunning = -1;
        QString changes; // for the log
    };
}
