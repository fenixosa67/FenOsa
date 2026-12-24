// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/services/ServiceTypes.h"

namespace Fenosa {
    // What the window says when the engine has refused something. The engine's own words are English and meant for programs
    // that use the control API. `otherwise` is for the refusals that need no words of their own.
    QString refusalText(const Engine::ServiceError &refusal, const QString &otherwise = {});
} // namespace Fenosa
