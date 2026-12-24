// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/RouterViews.hpp"

#include "FenOsaVersion.h"
#include "include/api/remote/RouterReaders.hpp"
#include "include/base/Dialogs.h"
#include "include/configs/EndpointOverride.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/engine/EngineControl.h"
#include "include/session/Core.h"
#include "include/session/Running.h"
#include "include/sys/KillSwitch.hpp"

#include <QJsonDocument>
#include <QSet>

namespace RemoteApi::Views {
    namespace {
        QJsonValue textOrNull(const QString &text) { return text.isEmpty() ? QJsonValue() : QJsonValue(text); }

        QString connectionStateText(Engine::ConnectionState state) {
            switch (state) {
                case Engine::ConnectionState::Connecting:
                    return QStringLiteral("connecting");
                case Engine::ConnectionState::Running:
                    return QStringLiteral("running");
                case Engine::ConnectionState::Stopping:
                    return QStringLiteral("stopping");
                case Engine::ConnectionState::Idle:
                    break;
            }
            return QStringLiteral("idle");
        }

        QString killSwitchText() {
            if (!Configs::dataManager->settingsRepo->kill_switch) return QStringLiteral("off");
            switch (Sys::KillSwitch::instance()->state()) {
                case Sys::KillSwitch::State::Arming:
                    return QStringLiteral("arming");
                case Sys::KillSwitch::State::Armed:
                    return QStringLiteral("armed");
                case Sys::KillSwitch::State::Failed:
                    return QStringLiteral("failed");
                case Sys::KillSwitch::State::Disabled:
                    break;
            }
            return QStringLiteral("off");
        }

        // Only a try that has failed shows that a system cannot do it.
        bool killSwitchCapability() {
#if defined(Q_OS_WIN) || defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
            if (Sys::KillSwitch::instance()->failureCode() == QLatin1String("unsupported")) return false;
#ifdef Q_OS_WIN
            return Core::IsPrivileged().value_or(true);
#else
            const auto rights = Core::Rights();
            return !rights || rights->killSwitch.value_or(rights->privileged);
#endif
#else
            return false;
#endif
        }

        // The test results are kept as text, "12.34 Mbps".
        qint64 speedInBits(const QString &speed) {
            const double bits = Configs::BitsPerSecond(speed);
            return bits < 0 ? -1 : qRound64(bits);
        }

        QString routeKind(const Configs::RouteProfile &route) {
            if (route.isRaw) return QStringLiteral("raw");
            return route.isRemote ? QStringLiteral("remote") : QStringLiteral("rules");
        }
    }

    // ---- As JSON ----

    QJsonObject status(Engine::EngineControl &engine) {
        const auto &settings = *Configs::dataManager->settingsRepo;
        const auto running = engine.runningSnapshot();
        const auto activeRoute = Configs::dataManager->routesRepo->GetRouteProfile(Session::ActiveRouteId());
        const auto killSwitch = killSwitchText();
        const auto killSwitchError = killSwitch == QLatin1String("failed") ? Sys::KillSwitch::instance()->failureCode() : QString();

        QJsonObject json;
        json["state"] = connectionStateText(engine.connectionState());
        json["profile"] = running == nullptr ? QJsonValue() : profile(engine, running);
        json["last_profile_id"] = engine.resolveLastProfile();
        json["tun"] = settings.spmode_vpn;
        json["tun_conflict"] = textOrNull(engine.tunBlockedReason());
        json["system_proxy"] = settings.spmode_system_proxy;
        json["route"] = activeRoute == nullptr ? QJsonValue() : route(*activeRoute);
        json["kill_switch"] = killSwitch;
        json["kill_switch_error"] = textOrNull(killSwitchError);
        json["core"] = settings.core_running;
        json["inbound"] = QJsonObject{
            {"enabled", !settings.disable_mixed_inbound},
            {"address", settings.inbound_address},
            {"port", settings.inbound_socks_port},
        };
        json["capabilities"] = QJsonObject{
            {"tun", tunCapability()},
            {"kill_switch", killSwitchCapability()},
            {"headless", !IsGuiApp()},
        };
        json["restart_needed"] = engine.restartPending();
        json["degraded"] = textOrNull(engine.degradedReason());
        json["version"] = QStringLiteral(FENOSA_VERSION);
        return json;
    }

    QJsonObject profile(const Engine::EngineControl &engine, const ProfilePtr &profile) {
        const auto running = engine.runningSnapshot();
        return {
            {"id", profile->id},
            {"group", profile->gid},
            {"name", nameOf(*profile)},
            {"type", profile->type},
            {"address", Configs::DisplayEffectiveAddress(profile)},
            {"latency_ms", profile->IsUnavailable() ? -1 : profile->latency},
            {"latency_at", profile->latency_at},
            {"download_bps", speedInBits(profile->dl_speed)},
            {"upload_bps", speedInBits(profile->ul_speed)},
            {"country", profile->test_country},
            {"ip_out", profile->ip_out},
            {"traffic_up", profile->traffic_uplink},
            {"traffic_down", profile->traffic_downlink},
            {"running", running != nullptr && running->id == profile->id},
        };
    }

    QJsonObject group(const Configs::Group &group) {
        const auto ids = group.Profiles();
        const bool isSubscription = !group.url.isEmpty();
        // With a routing profile that is gone, the group uses the one for all servers.
        const bool hasRoute = group.route_id >= 0 && Configs::dataManager->routesRepo->HasRouteProfile(group.route_id);
        return {
            {"id", group.id},
            {"name", group.name},
            {"subscription", isSubscription},
            {"archived", group.archive},
            {"profile_count", static_cast<qint64>(QSet<int>(ids.begin(), ids.end()).size())},
            {"updated_at", isSubscription ? group.sub_last_update : 0},
            {"route_id", hasRoute ? group.route_id : -1},
            {"import_route", isSubscription && group.import_sub_route},
        };
    }

    QJsonObject route(const Configs::RouteProfile &route) {
        return {
            {"id", route.id},
            {"name", route.name},
            {"active", route.id == Configs::dataManager->settingsRepo->current_route_id}, // the user's choice for all servers
            {"in_use", route.id == Session::ActiveRouteId()},                             // a group may have its own
            {"source_group_id", route.source_gid},
            {"kind", routeKind(route)},
        };
    }

    // ---- For more than one endpoint ----

    QString nameOf(const Configs::Profile &profile) { return profile.outbound ? profile.outbound->name : profile.name; }

    QList<int> groupOrder() {
        const auto &groups = *Configs::dataManager->groupsRepo;
        auto order = groups.GetGroupsTabOrder();
        for (const int id : groups.GetAllGroupIds()) {
            if (!order.contains(id)) order << id;
        }
        return order;
    }

    QList<int> shownProfiles(const Configs::Group &group) {
        QList<int> ids;
        QSet<int> seen;
        for (const int id : group.DisplayedProfiles()) {
            if (!seen.contains(id)) ids << id;
            seen << id;
        }
        return ids;
    }

    QList<ProfilePtr> profilesNamed(const NameFilter &filter, const QList<int> &ids) {
        auto profiles = Configs::dataManager->profilesRepo->GetProfileBatch(ids);
        profiles.removeIf([&filter](const ProfilePtr &profile) { return !filter.matches(nameOf(*profile)); });
        return profiles;
    }

    QJsonValue tunCapability() {
        if (Configs::dataManager->settingsRepo->disable_privilege_req) return true;
#ifdef Q_OS_WIN
        const auto privileged = Core::IsPrivileged();
        return privileged ? QJsonValue(*privileged) : QJsonValue();
#else
        const auto rights = Core::Rights();
        if (!rights) return {};
        return rights->privileged && rights->tunDevice.value_or(true) && rights->netAdmin.value_or(true);
#endif
    }
}
