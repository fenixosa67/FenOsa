// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/services/ServiceTypes.h"

#include <QString>

#include <functional>

// What the services have in common when they answer.
namespace Engine {
    // Calls it on the main thread, but never before the caller has returned: who asks for something must not get the answer while
    // still asking.
    void AnswerLater(const std::function<void()> &answer);

    // Whether FenOsa would load something from this address: a complete http or https URL.
    bool IsWebUrl(const QString &text);

    ServiceError BadRequest(const QString &message);
    ServiceError UnknownGroup(int id);
    ServiceError ArchivedGroup();
}
