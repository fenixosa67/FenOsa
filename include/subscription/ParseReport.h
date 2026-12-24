// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/validation/Validation.h"

#include <QList>
#include <QString>

// What reading a document or a link says about it.
namespace Subscription {
    // A subscription that a document points to without carrying its servers.
    struct LinkedSubscription {
        QString name;
        QString url;
    };

    // About one server, or about a whole document.
    struct ParseReport {
        // What the entry is called in the report. Never the link itself: it holds the password.
        QString source;
        bool imported = false;
        Validation::Issues issues;
        bool document = false;
        QList<LinkedSubscription> subscriptions;
    };
}
