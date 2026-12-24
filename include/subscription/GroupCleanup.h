// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/subscription/ImportFilter.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

#include <functional>
#include <memory>

namespace Configs {
    class Group;
    class Profile;
    struct HopReference;
}

namespace Subscription {
    using ServerPtr = std::shared_ptr<Configs::Profile>;

    // Names one per line behind a mark; of very many only the number.
    QString Listed(const QStringList &names, const QString &mark, const QString &word);

    // Reads the servers in portions, as a group may be larger than memory allows at once.
    void EachServer(const QList<int> &ids, const std::function<void(const ServerPtr &)> &visit);

    // Deletes servers of one group by its rules, and remembers what became of them for the log and for whoever is connected.
    class GroupCleanup {
    public:
        struct Removal {
            QList<int> deleted;
            // Spared because the user is connected through them.
            QList<int> spared;
        };

        explicit GroupCleanup(std::shared_ptr<Configs::Group> group) : group(std::move(group)) {}

        // The group's servers. Auto selectors are made here, not sent by the provider, so no rule of a subscription concerns them.
        [[nodiscard]] QList<int> servers() const;

        // If the database refuses, failed() is true from then on; the database itself tells the user.
        Removal remove(const QList<int> &ids);

        // Duplicates, insecure and invalid servers, as far as the group's options ask for it.
        void removeFlagged();

        // Removes the servers outside the rules and returns those whose country is not known. While there are any, nothing is
        // removed unless this is the last pass. Where each server exits is remembered with the group, so that a refused one
        // does not have to be imported again to be tested.
        QList<int> applyCountries(const CountryRules &rules, QHash<QByteArray, QString> verdicts, bool last);

        // The servers that a test begun at this time (Unix seconds) could not reach.
        void removeUnavailable(qint64 testedSince);

        // The server in use may have been deleted: connects to the one that took its place, if that is certain.
        void reconnect() const;

        // What was done, for the log; begins with a line break unless empty.
        [[nodiscard]] QString account() const;

        [[nodiscard]] bool failed() const { return troubled; }

        // Everything deleted so far.
        [[nodiscard]] const QList<int> &deleted() const { return gone; }
        // Those that a rule would have deleted, had they not been in use.
        [[nodiscard]] const QSet<int> &spared() const { return inUse; }

    private:
        void removeAndTell(const QString &heading, const QList<ServerPtr> &doomed);

        std::shared_ptr<Configs::Group> group;
        QString sections;
        QStringList leftBy; // groups that lost their first or last hop
        QList<int> gone;
        QSet<int> inUse;
        ServerPtr stopped;
        bool troubled = false;
    };
}
