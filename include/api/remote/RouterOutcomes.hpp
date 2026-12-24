// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Message.hpp"

#include <QJsonObject>
#include <QString>

namespace Subscription {
    struct UpdateOutcome;
}

// What clients hear about an import or the update of a group.
namespace RemoteApi::Outcomes {
    QString whyFailed(const Subscription::UpdateOutcome &outcome);
    Response failed(const Subscription::UpdateOutcome &outcome, const QString &message);

    QJsonObject ofUpdate(const Subscription::UpdateOutcome &outcome); // also one that failed
    Response ofImport(const Subscription::UpdateOutcome &outcome);

    // Only http and https. With file:// a client on another computer could read the files of this one.
    bool isWebAddress(const QString &text);
}
