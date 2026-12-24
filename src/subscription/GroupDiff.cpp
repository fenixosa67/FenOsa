// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/GroupDiff.h"

namespace Subscription {
    GroupDiff::GroupDiff(const QList<SavedServer> &servers) : saved(servers) {
        for (const auto &server : saved) byContent.add(server.content, server.id);
    }

    std::optional<int> GroupDiff::arrive(const QByteArray &content) {
        seen << content;
        const auto id = byContent.next(content);
        if (id) matched << *id;
        return id;
    }

    GroupChanges GroupDiff::changes(const QList<ArrivedServer> &arrived) const {
        auto settled = matched;
        QHash<int, ServerUpdate> updates;

        // Pairs what is left on both sides by one property; a server without it stays out.
        const auto pairBy = [&](auto propertyOfSaved, auto propertyOfArrived, bool byName) {
            Waiting<decltype(propertyOfSaved(saved.first()))> waiting;
            for (const auto &server : saved) {
                if (settled.contains(server.id)) continue;
                if (const auto property = propertyOfSaved(server); !property.isEmpty()) waiting.add(property, server.id);
            }
            for (const auto &server : arrived) {
                if (server.id < 0 || server.same || updates.contains(server.id)) continue;
                const auto property = propertyOfArrived(server);
                if (property.isEmpty()) continue;
                if (const auto id = waiting.next(property)) {
                    settled << *id;
                    updates.insert(server.id, {*id, server.id, byName});
                }
            }
        };
        // An exact copy on the other side means the server did not change, so there is nothing to pair by identity.
        pairBy([this](const SavedServer &server) { return seen.contains(server.content) ? QByteArray() : server.identity; },
               [](const ArrivedServer &server) { return server.repeated ? QByteArray() : server.identity; }, false);
        pairBy([](const SavedServer &server) { return server.name; }, [](const ArrivedServer &server) { return server.name; }, true);

        GroupChanges result;
        for (const auto &server : saved) {
            if (settled.contains(server.id)) continue;
            result.obsolete << server.id;
            result.deleted << server.label;
        }
        for (const auto &server : arrived) {
            if (server.id < 0) continue;
            const auto update = updates.constFind(server.id);
            if (server.same || update == updates.constEnd()) {
                result.order << server.id;
                if (!server.same) result.added << server.label;
            } else {
                result.order << update->savedId;
                result.updates << *update;
                result.updated << server.label;
                result.obsolete << server.id;
            }
        }
        return result;
    }
}
