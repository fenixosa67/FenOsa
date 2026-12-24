// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonValue>
#include <QList>

#include <optional>
#include <utility>

namespace Configs {
    // The plain kind of TOML that MasterDnsVPN is configured with: "KEY = value", where a value is a text, a number, a switch or a list of
    // these, and "#" before a remark. The heads of sections are passed over. In the order of the text; of equal keys the last value counts.
    using TomlEntries = QList<std::pair<QString, QJsonValue>>;
    std::optional<TomlEntries> ReadFlatToml(const QString &text);
}
