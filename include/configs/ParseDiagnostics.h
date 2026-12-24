// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/validation/Validation.h"

// Remarks about an entry while it is read. They go to whoever listens on this thread;
// when nobody does (a server read from the database, a copy), they are dropped.
namespace Configs::ParseDiag {
    using Validation::Issue;
    using Validation::Issues;
    using Validation::Severity;

    // Listens for its lifetime, in place of the scope around it.
    class Scope {
    public:
        Scope();
        ~Scope();
        Q_DISABLE_COPY_MOVE(Scope)

        [[nodiscard]] bool hasError() const { return Validation::HasError(heard); }
        [[nodiscard]] const Issues &issues() const { return heard; }

        // Hands the remarks over and goes on with an empty list.
        Issues take() { return std::exchange(heard, {}); }

    private:
        friend void Report(Issue issue);

        Issues heard;
        Scope *outer;
    };

    // Whether anybody listens, for remarks that take work to put together.
    [[nodiscard]] bool Active();

    void Report(Issue issue);

    inline void Warn(const QString &field, const QString &message, const QString &value = {}) {
        Report({Severity::Warning, field, message, value});
    }

    inline void Error(const QString &field, const QString &message, const QString &value = {}) {
        Report({Severity::Error, field, message, value});
    }

    // For a validator's answer: reports the problem, if there is one, and says whether the value may be used.
    inline bool Accept(const QString &field, const QString &problem, const QString &value = {}, Severity severity = Severity::Warning) {
        if (!problem.isEmpty()) Report({severity, field, problem, value});
        return problem.isEmpty();
    }
}
