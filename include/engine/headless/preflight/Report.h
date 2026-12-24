// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <QStringList>

namespace Headless::Preflight {
    // Failure is for what would stop every work: the data folder, TLS, the core, a port that is needed.
    enum class Verdict { Ok, Info, Warning, Failure };

    // One line of the report, in plain English.
    struct Finding {
        Verdict verdict = Verdict::Info;
        QString text;
        QStringList fixes; // what the user can do, best first
    };

    // Prints each finding at once: some checks take seconds.
    class Report {
    public:
        void add(const Finding &finding);
        // The last line.
        void finish() const;

        [[nodiscard]] bool hasFailures() const { return m_failures > 0; }

    private:
        int m_failures = 0;
        int m_warnings = 0;
    };
} // namespace Headless::Preflight
