// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/headless/preflight/Report.h"

#include <QJsonObject>
#include <QProcessEnvironment>
#include <QString>

#include <optional>

namespace Headless::Preflight {
    // What FenOsaCore --check says about itself: JSON on one line. It runs the core for a moment, with the rights that it has.
    class CoreReport {
    public:
        // Waits five seconds at most.
        static CoreReport ask(const QString &program, const QProcessEnvironment &env);

        // For the report. After a failure or a warning there are no answers.
        [[nodiscard]] const Finding &finding() const { return m_finding; }
        [[nodiscard]] const QString &program() const { return m_program; }

        [[nodiscard]] bool hasAnswers() const { return m_answers.has_value(); }
        // Nothing, -1 or an empty text when the core does not say.
        [[nodiscard]] std::optional<bool> flag(const char *name) const;
        [[nodiscard]] int number(const char *name) const;
        [[nodiscard]] QString text(const char *name) const;

    private:
        struct Run;

        [[nodiscard]] Finding judgeFile() const;
        [[nodiscard]] Run start(const QProcessEnvironment &env) const;
        [[nodiscard]] Finding judge(const Run &run);
        [[nodiscard]] Finding judgeSilence(const Run &run) const;
        [[nodiscard]] QString identity() const;

        QString m_program;
        Finding m_finding;
        std::optional<QJsonObject> m_answers;
    };
} // namespace Headless::Preflight
