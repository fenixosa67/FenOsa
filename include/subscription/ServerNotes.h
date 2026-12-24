// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/entities/SubscriptionOptions.h"

#include <QByteArray>
#include <QString>

#include <functional>

// What a server tells about a subscription besides its servers.
namespace Subscription::ServerNotes {
    using HeaderOf = std::function<QString(QByteArrayView name)>;

    // From the headers and, for what they leave out, from the "#key: value" lines at the top of the document.
    Configs::SubUserInfo read(const HeaderOf &header, const QByteArray &body);

    // The name in a Content-Disposition header without its extension; empty when it says nothing.
    QString fileName(const QString &disposition);

    // The text with every address cut down to its host.
    QString withoutAddresses(const QString &text, const QString &url);
}
