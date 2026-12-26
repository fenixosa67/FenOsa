// FenOsa · 2026-12-26 · GPL-3.0
#pragma once

#include "include/ui/fenosa/Backend.h"

namespace Configs {
    class Profile;
}

namespace Fenosa {
    // The protocol, how it is carried, how it is encrypted, and whether the provider sent it as a configuration.
    QList<ServerTag> serverTags(const Configs::Profile &profile);
}
