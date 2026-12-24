// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/RouteProfile.h"

#include <QString>

#include <memory>

class QJsonObject;

namespace Routing {
    // What came out of a routing profile that somebody else wrote.
    struct RouteReading {
        std::shared_ptr<Configs::RouteProfile> profile; // not saved yet; none on an error, and when nothing is offered
        int taken = 0;                                  // entries that became rules
        int skipped = 0;                                // and those that could not
        QString error;
    };

    // The routing profile of the Happ app: lists of sites and addresses for "direct", "proxy" and "block", and the order in which
    // they are looked at.
    RouteReading ReadHappRoute(const QJsonObject &json);
}
