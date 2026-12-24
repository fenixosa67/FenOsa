// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/SettingsValues.h"
#include "include/engine/services/ServiceTypes.h"

#include <QStringList>

#include <functional>
#include <optional>

// The way for every change of a setting that something has to be done about, whether it comes from a window, a menu or the control
// API. What the program only notes for itself (sizes of windows, sorting, history, what was on last) can be saved directly with
// SettingsRepo::Save. Main thread only.
namespace Engine::SettingsService {
    struct ApplyOptions {
        // There is a user to ask if the program or Tun has to start again for it. Otherwise that is only written to the log.
        bool interactive = false;
    };

    struct ApplyResult {
        QStringList changed;        // by their names in the database
        quint32 effects = 0;        // SettingsSchema::Effect
        bool restartNeeded = false; // what runs now goes on with the old values
    };

    // Takes over the settings with the names `keys`. Nothing is saved if it returns an error.
    std::optional<ServiceError> Apply(const Configs::SettingsValues &proposed, const QStringList &keys, const ApplyOptions &options = {},
                                      ApplyResult *result = nullptr);

    // Takes over what a window has changed since it took the snapshot, and leaves alone what changed elsewhere meanwhile.
    std::optional<ServiceError> ApplyEdit(const Configs::SettingsValues &snapshot, const Configs::SettingsValues &proposed,
                                          const ApplyOptions &options = {}, ApplyResult *result = nullptr);

    // `edit` changes a copy of the current values.
    std::optional<ServiceError> Update(const std::function<void(Configs::SettingsValues &)> &edit, const ApplyOptions &options = {},
                                       ApplyResult *result = nullptr);

    // The refusal while the program is ending.
    ServiceError Exiting();
}
