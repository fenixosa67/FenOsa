// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/services/ServiceTypes.h"
#include "include/subscription/GroupUpdater.h"

#include <QList>
#include <QString>

#include <functional>
#include <memory>
#include <optional>

namespace Configs {
    class Group;
}

// Changes to groups, from the window and from the API alike. Main thread. What returns a ServiceError has changed nothing then,
// and every change is announced with EngineEvents::GroupsChanged.
namespace Engine::GroupService {
    struct NewGroup {
        QString name;
        QString url; // of a subscription, http or https; empty for a group without one
        bool autoUpdate = true;
        int routeId = -1;         // -1: the routing profile that is chosen for all
        bool importRoute = false; // take the routing rules of the subscription, so there has to be one
    };

    // New groups get the last tab. The second one is for a group that is filled in already.
    std::optional<ServiceError> Add(const NewGroup &spec, int *groupId);
    std::optional<ServiceError> Add(const std::shared_ptr<Configs::Group> &group);

    // Saves what was changed in the group. restartNeeded: the running profile was started with the old values.
    std::optional<ServiceError> Save(const std::shared_ptr<Configs::Group> &group, bool restartNeeded = false);

    using UpdateDone = std::function<void(const Subscription::UpdateOutcome &outcome)>;

    // Updates a subscription without any window. If it is being updated already, `done` waits for that update. It is always called
    // after this has returned.
    std::optional<ServiceError> Update(int groupId, const UpdateDone &done);

    using UpdateAllDone = std::function<void(const QList<Subscription::UpdateOutcome> &outcomes)>;

    // Updates all subscriptions but the archived ones and returns their groups in the order of the tabs. `done` gets the outcomes
    // in the same order when the last update is over, and also when there is none at all.
    QList<int> UpdateAll(const UpdateAllDone &done);

    // Why the group cannot be deleted now. Whoever calls Delete stops a running profile of the group before that.
    std::optional<ServiceError> CheckDelete(int groupId);

    // Deletes the group with its profiles and with the routing profiles that its subscription has brought. Whatever pointed there
    // gets another target, and a restart is asked for if the running profile goes through one of the deleted ones.
    std::optional<ServiceError> Delete(int groupId);
}
