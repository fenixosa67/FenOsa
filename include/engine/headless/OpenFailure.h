// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

#include <exception>

namespace Headless {
    // Why the database in the data folder could not be opened, as the log and the service manager should hear it.
    struct OpenFailure {
        int exitCode; // Config: starting again would not help
        QString text; // with advice, if there is any

        static OpenFailure of(const std::exception &problem, const QString &configFolder);
    };
} // namespace Headless
