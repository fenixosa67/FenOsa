// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/validation/Validation.h"

namespace Configs {
    // Says what is wrong with the keys of one object. An empty message means that nothing is.
    class XrayReport {
    public:
        // `at` is the path of the object, empty or with a dot at the end.
        XrayReport(Validation::Issues &into, const QString &at) : into(into), at(at) {}

        void error(const QString &key, const QString &message, const QString &value = {}) const { add(Validation::Severity::Error, key, message, value); }
        void warning(const QString &key, const QString &message, const QString &value = {}) const { add(Validation::Severity::Warning, key, message, value); }

        // For an object in it.
        [[nodiscard]] XrayReport within(const QString &key) const { return {into, at + key + QLatin1Char('.')}; }

    private:
        void add(Validation::Severity severity, const QString &key, const QString &message, const QString &value) const {
            if (!message.isEmpty()) into.append({severity, at + key, message, value});
        }

        Validation::Issues &into;
        QString at;
    };
}
