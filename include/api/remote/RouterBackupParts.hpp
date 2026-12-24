// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QStringList>

namespace Configs {
    struct BackupParts;
}

namespace RemoteApi {
    class BodyReader;

    // "parts": known names, each once. Empty when the client leaves the choice to FenOsa, and after an error.
    QStringList readPartNames(BodyReader &body);

    Configs::BackupParts partsNamed(const QStringList &names);
}
