// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EngineTypes.h"
#include "include/engine/services/ServiceTypes.h"

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

namespace Configs {
    class Profile;
}

// Changes of saved profiles by a window or by the control API. They are announced with EngineEvents and, if what runs now uses
// one of the profiles, ask for a restart. Main thread only.
namespace Engine::ProfileService {
    // --- Whole profiles

    struct DeleteOptions {
        bool stopRunning = false; // otherwise a running profile is refused as "busy"
        bool interactive = true;  // whether there is a user to show a failed stop to
    };
    // Profiles that used one of them as front or landing proxy go without it from then on.
    std::optional<ServiceError> Delete(const QList<int> &profileIds, int *deleted = nullptr, const DeleteOptions &options = {});

    // Puts a new profile at the end of the group.
    std::optional<ServiceError> Add(const std::shared_ptr<Configs::Profile> &profile, int groupId);

    // Saves profiles that were changed in place. If some were deleted meanwhile, the error names the first one, and the others are
    // saved all the same.
    std::optional<ServiceError> Save(const QList<std::shared_ptr<Configs::Profile>> &profiles);

    // Deletes those that did not answer the last test, out of these or, if there are none given, out of the current group. The one
    // that runs stays. Returns how many are gone.
    int RemoveUnavailable(QList<int> profileIds);

    // Forgets the results of one kind of test or of all. Returns how many profiles there were, and their groups in *groupIds.
    int ClearTestResults(const QList<int> &profileIds, QList<int> *groupIds = nullptr, std::optional<TestKind> kind = std::nullopt);

    // --- What a profile is set to, for the control API

    struct ProfileConfig {
        QString type;
        QString name;
        QJsonObject outbound; // as it is saved
        QString link;         // empty for a type that has none
        QString notEditable;  // why the API cannot edit it; empty if it can
    };
    // None if there is no such profile.
    std::optional<ProfileConfig> ReadConfig(int profileId);

    // Why the API cannot edit the profile now, whatever it would be set to.
    std::optional<ServiceError> CheckConfigEdit(int profileId);

    // One of the two.
    struct ConfigInput {
        std::optional<QJsonObject> outbound;
        std::optional<QString> link;
    };
    struct ConfigApplied {
        QStringList warnings;
    };
    // Sets the profile, which keeps its type, to what was sent. The input is checked as an import is, and nothing changes if it is
    // refused. Not while something starts, stops or is tested.
    std::optional<ServiceError> ApplyConfig(int profileId, const ConfigInput &input, ConfigApplied *applied);
}
