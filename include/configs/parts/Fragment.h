// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/configs/parts/Part.h"

// The greeting of TLS cut into pieces by the dialer, below TLS itself. Its sizes and pauses are the same for all servers.
namespace Configs {
    // Otherwise the core's TLS cuts it.
    bool IsFragmentingByDialer();

    // What is wrong with the sizes and pauses in the program's settings, if they are in use.
    QString FragmentSettingsError();

    QJsonObject DialerFragment();
} // namespace Configs
