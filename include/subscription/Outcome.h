// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/subscription/Download.h"
#include "include/subscription/ImportReport.h"

#include <QList>
#include <QString>

namespace Subscription {
    // How the update of a group or a quiet import ended. Unless it is ok(), the group was left as it was,
    // except that some servers may be left over after a Database failure.
    struct UpdateOutcome {
        enum class Failure {
            None,
            NoGroup,  // deleted or archived
            Fetch,    // not downloaded
            Empty,    // downloaded, but there is nothing to take
            Database,
            Internal,
        };

        int gid = -1;
        Failure failure = Failure::None;

        // About the device ID, for the window to act on.
        HwidAnswer deviceAnswer;
        bool sentDeviceId = false;

        // For the API, in English and without addresses.
        QString error;

        // An import: the new servers in the document's order.
        QList<int> addedIds;

        // An update: how many servers it touched.
        int added = 0;
        int updated = 0;
        int removed = 0;
        int kept = 0;

        ImportReport report;

        [[nodiscard]] bool ok() const { return failure == Failure::None; }

        static UpdateOutcome failed(int gid, Failure failure, const QString &error);
        static UpdateOutcome groupGone(int gid);
    };
}
