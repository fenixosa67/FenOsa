// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonParseError>
#include <QString>

#include <string_view>

namespace Subscription::Reading {
    // Where the text stops being JSON and why. Columns count bytes; the reason is Qt's own and stays in English.
    QString JsonProblem(std::string_view text, const QJsonParseError &error);
}
