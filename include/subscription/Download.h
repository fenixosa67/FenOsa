// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/SubscriptionOptions.h"
#include "include/device/Device.h"

#include <QByteArray>
#include <QString>

namespace Configs {
    class Group;
}

namespace Subscription {
    // How the program introduces itself to the server of a subscription.
    struct RequestIdentity {
        QString userAgent;
        bool sendHwid = false;
        DeviceDetails device;
        Configs::subTlsVersion tlsVersion = Configs::subTlsVersion::automatic;
        Configs::subHttpVersion httpVersion = Configs::subHttpVersion::automatic;
    };

    // The settings for all subscriptions with the group's own over them; without a group the former alone.
    RequestIdentity ResolveIdentity(const Configs::Group *group);

    // Why nothing may be loaded from this address, or empty. With the "https only" setting on,
    // plain http is left for this computer alone.
    QString TransportProblem(const QString &url);

    // What a provider's panel says about the device ID.
    struct HwidAnswer {
        bool active = false;
        bool notSupported = false;
        bool limitReached = false;
        bool blocked = false;
        int status = 0;

        // It serves only apps that send the ID.
        [[nodiscard]] bool required() const { return notSupported || (active && status >= 400 && status < 500); }

        // What it sent instead of the subscription is a placeholder or an error page.
        [[nodiscard]] bool refused() const { return required() || limitReached || blocked; }
    };

    struct Download {
        // Empty when the document arrived. Without addresses: an address of a subscription is its password.
        QString error;
        QByteArray body;
        // What the server says about the subscription, in its headers or at the top of the document.
        Configs::SubUserInfo info;
        // The header with a link to routing rules, if any.
        QString routing;
        // The document's name as a file, unless it says nothing.
        QString fileName;
        // Filled in after a failed download too.
        HwidAnswer device;

        [[nodiscard]] bool ok() const { return error.isEmpty(); }
    };

    // title: what the log calls the subscription. Blocks until the answer is here. A provider that turns the program's own name away
    // without a reason is asked again under names that providers know.
    Download Fetch(const QString &url, const QString &title, const RequestIdentity &identity);

    // Whether the document is a page for a browser.
    bool IsWebPage(const QByteArray &body);
}
