// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterEndpoints.hpp"

namespace RemoteApi {
    std::span<const Endpoint> Endpoints() {
        constexpr auto everyone = Access::Everyone;
        constexpr auto admin = Access::Admin;
        // The first match counts, so a fixed name goes before an "{id}" in the same place.
        static constexpr Endpoint table[] = {
            {QLatin1String("GET"), QLatin1String("/v1/status"), everyone, Handlers::getStatus},
            {QLatin1String("GET"), QLatin1String("/v1/events"), everyone, Handlers::getEvents},
            {QLatin1String("GET"), QLatin1String("/v1/logs"), admin, Handlers::getLogs},

            {QLatin1String("PUT"), QLatin1String("/v1/connection"), everyone, Handlers::putConnection},
            {QLatin1String("DELETE"), QLatin1String("/v1/connection"), everyone, Handlers::deleteConnection},
            {QLatin1String("PUT"), QLatin1String("/v1/modes"), everyone, Handlers::putModes},
            {QLatin1String("GET"), QLatin1String("/v1/connections"), admin, Handlers::getConnections},
            {QLatin1String("DELETE"), QLatin1String("/v1/connections"), admin, Handlers::deleteConnections},
            {QLatin1String("GET"), QLatin1String("/v1/stats/live"), everyone, Handlers::getLiveStats},
            {QLatin1String("GET"), QLatin1String("/v1/stats/traffic"), everyone, Handlers::getTrafficStats},

            {QLatin1String("GET"), QLatin1String("/v1/tests"), everyone, Handlers::getTests},
            {QLatin1String("POST"), QLatin1String("/v1/tests"), everyone, Handlers::postTest},
            {QLatin1String("GET"), QLatin1String("/v1/tests/{id}"), everyone, Handlers::getTest},
            {QLatin1String("DELETE"), QLatin1String("/v1/tests/{id}"), everyone, Handlers::deleteTest},
            {QLatin1String("DELETE"), QLatin1String("/v1/results"), everyone, Handlers::deleteResults},

            {QLatin1String("GET"), QLatin1String("/v1/profiles"), everyone, Handlers::getProfiles},
            {QLatin1String("DELETE"), QLatin1String("/v1/profiles"), admin, Handlers::deleteProfiles},
            {QLatin1String("GET"), QLatin1String("/v1/profiles/{id}"), everyone, Handlers::getProfile},
            {QLatin1String("GET"), QLatin1String("/v1/profiles/{id}/config"), admin, Handlers::getProfileConfig},
            {QLatin1String("PUT"), QLatin1String("/v1/profiles/{id}/config"), admin, Handlers::putProfileConfig},
            {QLatin1String("POST"), QLatin1String("/v1/import"), admin, Handlers::postImport},

            {QLatin1String("GET"), QLatin1String("/v1/groups"), everyone, Handlers::getGroups},
            {QLatin1String("POST"), QLatin1String("/v1/groups"), admin, Handlers::postGroup},
            {QLatin1String("POST"), QLatin1String("/v1/groups/update"), everyone, Handlers::postGroupsUpdate},
            {QLatin1String("DELETE"), QLatin1String("/v1/groups/{id}"), admin, Handlers::deleteGroup},
            {QLatin1String("POST"), QLatin1String("/v1/groups/{id}/update"), everyone, Handlers::postGroupUpdate},

            {QLatin1String("GET"), QLatin1String("/v1/routes"), everyone, Handlers::getRoutes},
            {QLatin1String("POST"), QLatin1String("/v1/routes"), admin, Handlers::postRoute},
            {QLatin1String("PUT"), QLatin1String("/v1/routes/active"), everyone, Handlers::putActiveRoute},
            {QLatin1String("GET"), QLatin1String("/v1/routes/schema"), everyone, Handlers::getRouteSchema},
            {QLatin1String("GET"), QLatin1String("/v1/routes/{id}"), everyone, Handlers::getRoute},
            {QLatin1String("PUT"), QLatin1String("/v1/routes/{id}"), admin, Handlers::putRoute},
            {QLatin1String("DELETE"), QLatin1String("/v1/routes/{id}"), admin, Handlers::deleteRoute},

            {QLatin1String("GET"), QLatin1String("/v1/settings"), everyone, Handlers::getSettings},
            {QLatin1String("PUT"), QLatin1String("/v1/settings"), admin, Handlers::putSettings},
            {QLatin1String("POST"), QLatin1String("/v1/rule-sets/update"), everyone, Handlers::postRuleSetsUpdate},
            {QLatin1String("GET"), QLatin1String("/v1/geo-assets"), everyone, Handlers::getGeoAssets},
            {QLatin1String("POST"), QLatin1String("/v1/geo-assets/update"), everyone, Handlers::postGeoAssetsUpdate},
            {QLatin1String("GET"), QLatin1String("/v1/warp"), everyone, Handlers::getWarp},
            {QLatin1String("PUT"), QLatin1String("/v1/warp"), admin, Handlers::putWarp},
            {QLatin1String("POST"), QLatin1String("/v1/warp/register"), admin, Handlers::postWarpRegister},

            {QLatin1String("POST"), QLatin1String("/v1/backups"), admin, Handlers::postBackup},
            {QLatin1String("GET"), QLatin1String("/v1/backups/{id}"), admin, Handlers::getBackup},
            {QLatin1String("DELETE"), QLatin1String("/v1/backups/{id}"), admin, Handlers::deleteBackup},
            {QLatin1String("POST"), QLatin1String("/v1/restores"), admin, Handlers::postRestore},
            {QLatin1String("GET"), QLatin1String("/v1/restores/{id}"), admin, Handlers::getRestore},
            {QLatin1String("PUT"), QLatin1String("/v1/restores/{id}"), admin, Handlers::putRestoreChunk},
            {QLatin1String("DELETE"), QLatin1String("/v1/restores/{id}"), admin, Handlers::deleteRestore},
            {QLatin1String("POST"), QLatin1String("/v1/restores/{id}/apply"), admin, Handlers::postRestoreApply},

            {QLatin1String("POST"), QLatin1String("/v1/restart"), admin, Handlers::postRestart},
            {QLatin1String("POST"), QLatin1String("/v1/shutdown"), admin, Handlers::postShutdown},
        };
        return table;
    }

    bool MatchPath(QStringView pattern, QStringView path, int &id) {
        const auto expected = pattern.split(u'/');
        const auto parts = path.split(u'/');
        if (parts.size() != expected.size()) return false;
        id = -1;
        for (qsizetype i = 0; i < parts.size(); ++i) {
            bool matches = parts[i] == expected[i];
            if (expected[i] == u"{id}") id = parts[i].toInt(&matches);
            if (!matches) return false;
        }
        return true;
    }
}
