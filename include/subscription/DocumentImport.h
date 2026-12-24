// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/subscription/Outcome.h"

namespace Subscription {
    struct NamedDocument {
        QByteArray body;
        // Of the file it came from, without the extension.
        QString fileName;
    };

    // Adds all servers of the documents to a group, -1 for the one that the window shows, and reports to the log. Unless quiet,
    // a window shows what went wrong. emptyReason: what to say when there is not a single server, if more is known than that.
    UpdateOutcome ImportDocuments(int gid, const QList<NamedDocument> &documents, bool quiet, const QString &emptyReason = {});

    // The same with what is at an address, once: the group does not become a subscription.
    UpdateOutcome ImportFrom(const QString &url, int gid, bool quiet);

    void LogReport(const ImportReport &report);

    // Gives the report's window a button that adds the subscriptions to which the document only points.
    void OfferLinkedSubscriptions(ImportReport &report);
}
