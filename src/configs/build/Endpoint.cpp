// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/EndpointOverride.h"

#include <QMutex>

#include "include/configs/build/Lookup.h"
#include "include/configs/parts/Server.h"
#include "include/database/DatabaseManager.h"
#include "include/database/IpListsRepo.h"
#include "include/database/ProfilesRepo.h"

namespace Configs {
    namespace {
        EndpointResolution bestOfList(int listId) {
            EndpointResolution result;
            const auto list = dataManager->ipListsRepo->GetIpListHeader(listId);
            if (!list || list->IsHidden()) {
                result.problem = QObject::tr("The IP list no longer exists");
                return result;
            }
            result.origin = QObject::tr("IP list \"%1\"").arg(list->name);
            if (const auto best = dataManager->ipListsRepo->GetBestEntry(listId)) {
                result.address = best->cidr.section(u'/', 0, 0);
                result.port = best->port;
            } else {
                result.problem = QObject::tr("The IP list \"%1\" is empty").arg(list->name);
            }
            return result;
        }

        // Server lists ask for every row they draw.
        EndpointResolution shownEndpoint(const Profile &profile) {
            static QMutex mutex;
            static QHash<int, EndpointResolution> known;
            const auto &source = profile.endpoint;
            if (source.mode != EndpointSource::Mode::IpList) return {};
            const QMutexLocker lock(&mutex);
            const auto found = known.constFind(source.ipListId);
            return found != known.cend() ? *found : *known.insert(source.ipListId, ResolveEndpointSource(source));
        }
    } // namespace

    EndpointResolution ResolveEndpointSource(const EndpointSource &source) {
        if (source.mode != EndpointSource::Mode::IpList) return {};
        const auto *scope = Building::BuildScope::current_;
        if (scope == nullptr) return bestOfList(source.ipListId);
        auto &known = scope->memory_->lists_;
        const auto found = known.constFind(source.ipListId);
        return found != known.cend() ? *found : *known.insert(source.ipListId, bestOfList(source.ipListId));
    }

    std::shared_ptr<Profile> CloneProfileWithServer(const std::shared_ptr<Profile> &base, const QString &address, int port) {
        if (!Building::HasSingleServer(base)) return nullptr;
        auto copy = ProfilesRepo::NewProfile(base->type);
        if (copy->outbound == nullptr || copy->outbound->invalid) return nullptr;
        if (!copy->outbound->readSaved(base->outbound->saved())) return nullptr;
        copy->name = base->name;
        copy->gid = base->gid;
        // A password typed in for this connection is kept under the id of the original.
        copy->outbound->profile_id = base->id >= 0 ? base->id : base->outbound->profile_id;

        copy->outbound->moveTo(address, port);
        copy->id = -1;
        return copy;
    }

    QString DisplayEffectiveAddress(const std::shared_ptr<Profile> &profile) {
        if (profile == nullptr || profile->outbound == nullptr) return {};
        if (Building::HasSingleServer(profile)) {
            if (const auto endpoint = shownEndpoint(*profile); !endpoint.address.isEmpty()) {
                const auto copy = CloneProfileWithServer(profile, endpoint.address, endpoint.port);
                if (copy != nullptr) return copy->outbound->shownAddress();
            }
        }
        return profile->outbound->shownAddress();
    }
} // namespace Configs
