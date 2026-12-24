// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/RouteProfile.h"

// A profile whose rules come from the web or from a subscription, next to rules that the user has added.
namespace Routing {
    // Puts the rules of a new version in the places of the old ones; the user's own rules stay where they are. More rules than there
    // were follow the last of them, or come first when there were none. A rule that the user has switched off stays off, found by its
    // name. The profile takes over the rule objects of `fetched`.
    void ReplaceSourceRules(Configs::RouteProfile &profile, const Configs::RouteProfile &fetched);

    // Whether both send all traffic the same way, whatever else is different.
    bool SameRouting(const Configs::RouteProfile &one, const Configs::RouteProfile &other);
}
