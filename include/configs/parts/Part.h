// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QUrlQuery>

#include <optional>

#include "include/validation/Validation.h"

namespace clash {
    struct Entry;
}

// What the parts of a server (TLS, a transport, multiplexing and so on) share.
namespace Configs {
    // For the configuration of a core. With an error the object is of no use.
    struct BuildResult {
        QJsonObject object;
        QString error;
    };

    // Switched on, switched off, or empty: as the program's settings say.
    using Choice = std::optional<bool>;

    namespace Wire {
        class LinkIn;
    }
}
