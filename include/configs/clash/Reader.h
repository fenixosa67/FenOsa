// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <string>
#include <vector>

#include "3rdparty/fkYAML/node.hpp"

#include "include/configs/clash/Entry.h"

namespace clash {
    // An entry of the document's `proxy-providers`.
    struct Provider {
        std::string name, type, url;
    };

    // Everything that is not a mapping reads as an empty entry. Throws fkYAML's exception when `peers` is not a list.
    Entry ReadEntry(const fkyaml::node &entry);

    // Only the name, for reports about an entry that cannot be read.
    std::string ReadEntryName(const fkyaml::node &entry);

    std::vector<Provider> ReadProviders(const fkyaml::node &providers);
} // namespace clash
