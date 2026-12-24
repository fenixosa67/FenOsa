// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/subscription/ParseReport.h"

#include <QByteArray>
#include <QString>

#include <functional>
#include <memory>

namespace Configs {
    class Profile;
}

// Servers out of a downloaded subscription, a file or pasted text: links, sing-box, Xray, SIP008 and Clash configs, WireGuard,
// OpenVPN and OpenConnect files, exports of other apps, and any of these in Base64.
namespace Subscription {
    struct ReadingSink {
        // In the order of the document.
        std::function<void(std::shared_ptr<Configs::Profile>)> server;
        // Only entries with something to say get a report.
        std::function<void(const ParseReport &)> report;
    };

    // The file name becomes the name of a server that is alone in its file and has no name of its own.
    void ReadDocument(QByteArray document, const ReadingSink &sink, const QString &fileName = {});

    // The first link to a routing profile ("happ://routing/…") in a subscription; empty when it brings none.
    QString RoutingLinkIn(QByteArray document);
}
