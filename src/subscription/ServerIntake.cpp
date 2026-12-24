// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/ServerIntake.h"

#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"

#include <QCryptographicHash>
#include <QJsonDocument>

namespace Subscription {
    namespace {
        QByteArray digestOf(const QJsonObject &settings, const QByteArray &before = {}) {
            return QCryptographicHash::hash(before + QJsonDocument(settings).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256);
        }
    }

    QByteArray ContentOf(const Configs::Profile &server) { return digestOf(server.outbound->saved()); }

    QByteArray IdentityOf(const Configs::Profile &server) { return digestOf(server.outbound->identity(), server.type.toUtf8() + '|'); }

    void ServerIntake::add(const std::shared_ptr<Configs::Profile> &server, QByteArray content) {
        ArrivedServer entry{.label = server->outbound->titleWithType(), .name = server->outbound->name};
        if (known != nullptr) {
            if (content.isEmpty()) content = ContentOf(*server);
            entry.repeated = known->had(content);
            if (const auto saved = known->arrive(content)) {
                entry.id = *saved;
                entry.same = true;
                arrived << entry;
                return;
            }
            if (!entry.repeated) entry.identity = IdentityOf(*server);
        }
        places << arrived.size();
        arrived << entry;
        portion << server;

        constexpr qsizetype enough = 500;
        if (portion.size() >= enough) store();
    }

    void ServerIntake::store() {
        if (portion.isEmpty()) return;
        if (Configs::dataManager->profilesRepo->AddProfileBatch(portion, gid)) {
            for (qsizetype i = 0; i < portion.size(); ++i) {
                arrived[places[i]].id = portion[i]->id;
                added << portion[i]->id;
            }
            target = portion.first()->gid;
        }
        portion.clear();
        places.clear();
    }

    void ServerIntake::finish() {
        store();
        // At once rather than in the background: the list is about to be drawn.
        const auto &groups = Configs::dataManager->groupsRepo;
        if (const auto group = groups->GetGroup(target); group != nullptr && group->Reposition(added)) groups->Save(group);
    }

    QList<int> ServerIntake::ids() const {
        QList<int> result;
        for (const auto &server : arrived) {
            if (server.id >= 0) result << server.id;
        }
        return result;
    }
}
