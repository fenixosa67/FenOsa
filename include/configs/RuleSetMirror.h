// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/Choices.h"

#include <QString>

namespace Configs {
    // The same file on the mirror; any address but one of raw.githubusercontent.com stays as it is.
    QString OnMirror(const QString &url, Mirror mirror);
    // On the mirror that is chosen in the settings.
    QString OnMirror(const QString &url);
}
