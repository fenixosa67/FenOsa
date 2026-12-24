// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>

#include <memory>

namespace Configs {
    class Group;
    class Profile;
    class RouteProfile;
}

namespace Engine {
    class EngineControl;
}

namespace RemoteApi {
    class NameFilter;
}

// How FenOsa's things look in answers. Main thread.
namespace RemoteApi::Views {
    using ProfilePtr = std::shared_ptr<Configs::Profile>;

    // ---- As JSON ----
    QJsonObject status(Engine::EngineControl &engine);
    QJsonObject profile(const Engine::EngineControl &engine, const ProfilePtr &profile);
    QJsonObject group(const Configs::Group &group);
    QJsonObject route(const Configs::RouteProfile &route);

    // ---- For more than one endpoint ----
    QString nameOf(const Configs::Profile &profile);
    QList<int> groupOrder();                           // every group, as in the window
    QList<int> shownProfiles(const Configs::Group &group); // in the order of the window, each once
    QList<ProfilePtr> profilesNamed(const NameFilter &filter, const QList<int> &ids);

    // Whether Tun Mode can work here: true, false, or null while that is not known.
    QJsonValue tunCapability();
}
