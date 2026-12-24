// FenOsa · 2026-12-23 · GPL-3.0
#include "include/subscription/reading/JsonText.h"

#include <QCoreApplication>

#include <algorithm>

namespace Subscription::Reading {
    QString JsonProblem(std::string_view text, const QJsonParseError &error) {
        const auto read = text.substr(0, static_cast<std::size_t>(std::max(error.offset, 0)));
        const auto line = std::count(read.begin(), read.end(), '\n') + 1;
        const auto lastBreak = read.rfind('\n');
        const auto column = lastBreak == std::string_view::npos ? read.size() + 1 : read.size() - lastBreak;
        return QCoreApplication::translate("Validation", "Not valid JSON: %1 at line %2, column %3.")
            .arg(error.errorString(), QString::number(line), QString::number(column));
    }
}
