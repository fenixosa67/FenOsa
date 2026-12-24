// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <optional>
#include <string>

#include "3rdparty/fkYAML/node.hpp"

// How a single YAML value reads as a number, a switch or a text. Without a result the value is of another kind.
namespace clash::Scalars {
    // A whole number in the range of int, also written as text or as a float without a fraction.
    std::optional<int> wholeNumber(const fkyaml::node &value);

    // true, false, 1 and 0, also as text. yes, no, on and off are plain texts for mihomo and here.
    std::optional<bool> trueOrFalse(const fkyaml::node &value);

    std::optional<std::string> text(const fkyaml::node &value);

    // What a report shows: like text(), with a sign for a list or a mapping.
    std::string shown(const fkyaml::node &value);
} // namespace clash::Scalars
