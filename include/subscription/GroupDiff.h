// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QSet>
#include <QStringList>

#include <optional>

// What a freshly downloaded subscription changes in the servers its group already has.
namespace Subscription {
    // Saved servers waiting under one property; the first in the group is handed out first.
    template <typename Key>
    class Waiting {
    public:
        void add(const Key &key, int id) { ids[key] << id; }

        // Whether any server ever waited under the key, handed out or not.
        [[nodiscard]] bool knows(const Key &key) const { return ids.contains(key); }

        std::optional<int> next(const Key &key) {
            const auto found = ids.find(key);
            if (found == ids.end() || found->isEmpty()) return {};
            return found->takeFirst();
        }

    private:
        QHash<Key, QList<int>> ids;
    };

    struct SavedServer {
        int id = -1;
        // Digests of all its settings, and of only those that make it the same server.
        QByteArray content;
        QByteArray identity;
        // As the reports show it, and the bare name.
        QString label;
        QString name;
    };

    struct ArrivedServer {
        // Its row in the database, -1 when it could not be saved.
        int id = -1;
        // The group had exactly this server, and id is the old row.
        bool same = false;
        // The group had such a server, but other arrivals took them all.
        bool repeated = false;
        QByteArray identity;
        QString label;
        QString name;
    };

    struct ServerUpdate {
        int savedId = -1;
        int arrivedId = -1;
        // Only the names agree, so it may be another server.
        bool byName = false;
    };

    struct GroupChanges {
        // The group's servers in the subscription's order.
        QList<int> order;
        QList<ServerUpdate> updates;
        // Rows to delete: servers that are gone, and new rows whose settings move into an old one.
        QList<int> obsolete;
        QStringList added;
        QStringList updated;
        QStringList deleted;
    };

    // Every saved server is matched at most once: by equal content as servers arrive, then by identity, then by name.
    class GroupDiff {
    public:
        explicit GroupDiff(const QList<SavedServer> &servers);

        // Notes that such a server arrived: the saved row it already has, or none.
        std::optional<int> arrive(const QByteArray &content);

        [[nodiscard]] bool had(const QByteArray &content) const { return byContent.knows(content); }

        [[nodiscard]] GroupChanges changes(const QList<ArrivedServer> &arrived) const;

    private:
        QList<SavedServer> saved;
        Waiting<QByteArray> byContent;
        QSet<QByteArray> seen;
        QSet<int> matched;
    };
}
