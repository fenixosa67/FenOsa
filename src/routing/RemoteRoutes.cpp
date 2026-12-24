// FenOsa · 2026-12-23 · GPL-3.0
#include "include/routing/RemoteRoutes.h"

#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/configs/RuleSetMirror.h"
#include "include/database/DatabaseManager.h"
#include "include/database/RoutesRepo.h"
#include "include/database/entities/RouteSharing.h"
#include "include/engine/EngineEvents.h"
#include "include/net/Http.h"
#include "include/routing/SourceRules.h"
#include "include/session/Running.h"

#include <QDateTime>
#include <QList>
#include <QObject>

namespace Routing {
    namespace {
        // The network fills a copy, since the window and the build share the live object.
        struct RemoteUpdate {
            std::shared_ptr<Configs::RouteProfile> live;
            std::shared_ptr<Configs::RouteProfile> copy;
            QString warnings;
        };

        void logRemoteFailure(const QString &name, const QString &error) {
            LogForUser(QStringLiteral("<<<<<<<< ") + QObject::tr("Remote routing profile %1 failed: %2").arg(name, error));
        }

        QList<RemoteUpdate> remoteUpdates(bool onlyAutomatic) {
            QList<RemoteUpdate> updates;
            for (const auto &route : Configs::dataManager->routesRepo->GetAllRouteProfiles()) {
                const bool wanted = route->isRemote && !route->remoteURL.trimmed().isEmpty() && (route->autoUpdate || !onlyAutomatic);
                if (wanted) updates << RemoteUpdate{route, std::make_shared<Configs::RouteProfile>(*route), {}};
            }
            return updates;
        }

        bool loadRemote(RemoteUpdate &update) {
            const auto &name = update.copy->name;
            LogForUser(QStringLiteral(">>>>>>>> ") + QObject::tr("Updating remote routing profile: %1").arg(name));
            const auto error = UpdateFromWeb(update.copy, &update.warnings);
            if (!error.isEmpty()) logRemoteFailure(name, error);
            return error.isEmpty();
        }

        void saveRemote(const RemoteUpdate &update) {
            const auto &route = update.copy;
            const bool changed = !SameRouting(*route, *update.live);
            Configs::dataManager->routesRepo->Save(route);
            if (changed && route->id == Session::RunningRouteId()) Engine::EngineEvents::RoutingRestartNeeded();
            const auto done = QObject::tr("Remote routing profile updated: %1").arg(route->name);
            LogForUser(QStringLiteral("<<<<<<<< ") + (update.warnings.isEmpty() ? done : done + u'\n' + update.warnings));
        }

        void saveAllRemote(const QList<RemoteUpdate> &loaded, int failed) {
            int updated = 0;
            for (const auto &update : loaded) {
                const int id = update.copy->id;
                // Edited or deleted meanwhile: that stands, and the next update starts from it.
                if (Configs::dataManager->routesRepo->GetRouteProfile(id) != update.live) continue;
                saveRemote(update);
                ++updated;
            }
            if (updated > 0) Engine::EngineEvents::RoutesChanged();
            LogForUser(QObject::tr("Remote routing profiles: %1 updated, %2 failed").arg(updated).arg(failed));
        }
    }

    QString UpdateFromWeb(const std::shared_ptr<Configs::RouteProfile> &profile, QString *warnings) {
        if (profile == nullptr) return QObject::tr("internal error: null profile");
        if (!profile->isRemote) return QObject::tr("not a remote routing profile");
        const auto url = profile->remoteURL.trimmed();
        if (url.isEmpty()) return QObject::tr("remote URL is empty");

        const auto answer = Http::Get(Configs::OnMirror(url));
        if (!answer.error.isEmpty()) return answer.error;
        // Whoever owns the address must not get to add servers here.
        const auto route = Configs::ImportRoute(QString::fromUtf8(answer.data), Configs::SharedEndpoints::Skip);
        if (route.profile == nullptr) return route.error;
        if (route.profile->isRaw) return QObject::tr("the remote content is a raw routing profile, which is not supported for remote profiles yet");

        ReplaceSourceRules(*profile, *route.profile);
        profile->defaultOutboundID = route.profile->defaultOutboundID;
        if (profile->name.trimmed().isEmpty() && !route.profile->name.trimmed().isEmpty()) profile->name = route.profile->name;
        profile->remoteLastUpdate = QDateTime::currentSecsSinceEpoch();
        if (warnings != nullptr) *warnings = route.notes;
        return {};
    }

    void UpdateAllFromWeb(bool onlyAutomatic) {
        runOnNewThread([updates = remoteUpdates(onlyAutomatic)] {
            QList<RemoteUpdate> loaded;
            for (auto update : updates)
                if (loadRemote(update)) loaded << update;
            const auto failed = static_cast<int>(updates.size() - loaded.size());
            runOnUiThread([loaded, failed] { saveAllRemote(loaded, failed); });
        });
    }
}
