// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Message.hpp"
#include "include/engine/EngineTypes.h"

#include <QString>

namespace Engine {
    struct ServiceError;
}

// The errors that several endpoints answer with. Clients tell them apart by status and code.
namespace RemoteApi::Answers {
    Response badRequest(const QString &message);
    Response notFound(const QString &message);
    Response noProfiles(); // the selection is empty
    Response notAdmin();
    Response busy(const QString &message); // to be tried again later
    Response connectionBusy();             // a profile is starting or stopping
    Response exiting();
    Response internal(const QString &message);
    // `what` is open in a window: "this group". It begins the sentence.
    // An error without a code is one that nobody expected.
    Response ofService(const Engine::ServiceError &error);
    // For everything but Started. The engine's own words go before the usual ones.
    Response ofStart(Engine::StartOutcome outcome, const QString &engineText);
}
