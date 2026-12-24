// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/Outcome.h"

namespace Subscription {
    UpdateOutcome UpdateOutcome::failed(int gid, Failure failure, const QString &error) { return {.gid = gid, .failure = failure, .error = error}; }

    UpdateOutcome UpdateOutcome::groupGone(int gid) { return failed(gid, Failure::NoGroup, QStringLiteral("The group no longer exists.")); }
}
