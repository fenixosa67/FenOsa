// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

#include "include/configs/build/Draft.h"

namespace Configs::Building {
    // Writes the configuration of Xray, if any server of the draft runs on it. When the connection
    // ends with a server that brings a whole Xray configuration, our parts are added to that one.
    // Returns what is wrong, or nothing.
    [[nodiscard]] QString WriteXray(Draft &draft);

    // How long Xray keeps a connection that carries nothing, if the user wants another time than its own.
    void SetXrayIdleTime(QJsonObject &config);
} // namespace Configs::Building
