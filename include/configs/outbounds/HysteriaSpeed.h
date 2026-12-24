// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonValue>

#include <optional>

// Hysteria is told how fast the line is, in megabits per second. Everyone writes that in a way of their own.
namespace Configs {
    // "100 Mbps", "50 MB/s", or a plain number of megabits. What cannot be read is 0 and a remark about the field.
    int MbpsFromText(const QString &text, const QString &field);

    // The core's settings "up" and "down": bytes per second, or a number with a unit.
    std::optional<int> MbpsFromCore(const QJsonValue &speed);
} // namespace Configs
