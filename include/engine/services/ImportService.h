// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/services/ServiceTypes.h"
#include "include/subscription/GroupUpdater.h"

#include <QString>

#include <functional>
#include <optional>

// Brings servers into a group for somebody who is not at the window. Main thread.
namespace Engine::ImportService {
    enum class Source {
        Text, // links, a subscription, a configuration file
        Url,  // where to load such a text from, once
    };

    struct Request {
        Source source = Source::Text;
        QString payload;
        int groupId = -1; // -1: the group that the window shows at this moment
    };

    using Done = std::function<void(const Subscription::UpdateOutcome &outcome)>;

    // Why nothing can be imported into this group now.
    std::optional<ServiceError> CheckTarget(int groupId);

    // Starts an import without any window; its result is one line in the log. `done` is called on the main thread, always after
    // this has returned. `groupId` gets the group that the import goes to. A refusal means that nothing has been started.
    std::optional<ServiceError> Import(const Request &request, const Done &done, int *groupId = nullptr);
}
