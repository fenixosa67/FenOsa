// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/CoreReport.h"

#include "include/engine/headless/preflight/Paths.h"
#include "include/sys/ChildGroup.h"
#include "include/sys/ServiceManager.hpp"

#include <QDeadlineTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>

namespace Headless::Preflight {
    namespace {
        constexpr int coreAnswerMs = 5000;
        // Even when the start alone has taken all the time.
        constexpr qint64 coreLeastWaitMs = 100;
        constexpr int coreKillMs = 1000;
        constexpr qsizetype longestCoreError = 240;

        QString withoutRightsChecks(const QString &text) {
            return text + QStringLiteral("; the Tun and kill-switch checks are skipped");
        }

        QStringList wrongBuildFix() {
            return {QStringLiteral("check that it was built for this system (CPU architecture, C library, OS version)")};
        }

        // Programs say at the end why they give up.
        QString lastLineOf(const QByteArray &output) {
            const auto lines = QString::fromUtf8(output).split(QLatin1Char('\n'));
            for (auto line = lines.crbegin(); line != lines.crend(); ++line) {
                auto text = line->trimmed();
                if (text.isEmpty()) continue;
                text.replace(QRegularExpression(QStringLiteral("[\\x{00}-\\x{1f}]")), QStringLiteral(" "));
                return text.left(longestCoreError);
            }
            return {};
        }

        std::optional<QJsonObject> firstObjectIn(const QByteArray &output) {
            for (const auto &line : output.split('\n')) {
                const auto document = QJsonDocument::fromJson(line.trimmed());
                if (document.isObject()) return document.object();
            }
            return std::nullopt;
        }
    } // namespace

    struct CoreReport::Run {
        enum class End { NotStarted, TooSlow, Crashed, Exited };

        End end = End::NotStarted;
        int exitCode = 0;
        QByteArray output;
        QString error;

        // For the end of a sentence.
        [[nodiscard]] QString reason() const { return error.isEmpty() ? QString() : QStringLiteral(": ") + error; }
    };

    CoreReport CoreReport::ask(const QString &program, const QProcessEnvironment &env) {
        CoreReport report;
        report.m_program = program;
        report.m_finding = report.judgeFile();
        if (report.m_finding.verdict == Verdict::Ok) report.m_finding = report.judge(report.start(env));
        return report;
    }

    Finding CoreReport::judgeFile() const {
        const QFileInfo file(m_program);
        if (!file.exists()) {
            return {Verdict::Failure, QStringLiteral("core: %1 is missing").arg(shown(m_program)),
                    {QStringLiteral("reinstall FenOsa: FenOsaCore must sit next to the FenOsa binary")}};
        }
        if (file.isFile() && file.isExecutable()) return {Verdict::Ok, {}, {}};
#ifdef Q_OS_UNIX
        const auto fix = QStringLiteral("chmod +x ") + forCommand(m_program);
#else
        const auto fix = QStringLiteral("reinstall FenOsa");
#endif
        return {Verdict::Failure, QStringLiteral("core: %1 is not an executable file").arg(shown(m_program)), {fix}};
    }

    CoreReport::Run CoreReport::start(const QProcessEnvironment &env) const {
        // An old core does not know --check. With these it would begin to work and wait for us.
        auto coreEnv = Sys::ServiceManager::ChildEnvironment(env);
        for (const auto &name : {QStringLiteral("FENOSA_CORE_SOCKET"), QStringLiteral("FENOSA_GUARD")}) coreEnv.remove(name);
        QProcess process;
        process.setProcessEnvironment(coreEnv);
        process.setStandardInputFile(QProcess::nullDevice());
        Sys::ChildGroup::Use();
        Sys::ChildGroup::Prepare(&process);

        const QDeadlineTimer deadline(coreAnswerMs);
        process.start(m_program, {QStringLiteral("--check")});
        if (!process.waitForStarted(coreAnswerMs)) return {Run::End::NotStarted, 0, {}, process.errorString()};
        const int timeLeft = int(qMax(coreLeastWaitMs, deadline.remainingTime()));
        if (!process.waitForFinished(timeLeft) && process.state() != QProcess::NotRunning) {
            Sys::ChildGroup::Kill(&process);
            process.kill();
            process.waitForFinished(coreKillMs);
            return {Run::End::TooSlow, 0, {}, {}};
        }
        return {process.exitStatus() == QProcess::CrashExit ? Run::End::Crashed : Run::End::Exited, process.exitCode(),
                process.readAllStandardOutput(), lastLineOf(process.readAllStandardError())};
    }

    Finding CoreReport::judge(const Run &run) {
        const auto core = QStringLiteral("core: ") + shown(m_program);
        switch (run.end) {
            case Run::End::NotStarted:
                return {Verdict::Failure, core + QStringLiteral(" cannot be started: ") + run.error, wrongBuildFix()};
            case Run::End::TooSlow:
                return {Verdict::Warning, withoutRightsChecks(core + QStringLiteral(" --check did not answer within %1 s").arg(coreAnswerMs / 1000)), {}};
            case Run::End::Crashed:
                return {Verdict::Failure, core + QStringLiteral(" crashed at start") + run.reason(), wrongBuildFix()};
            case Run::End::Exited:
                break;
        }
        m_answers = firstObjectIn(run.output);
        if (!m_answers) return judgeSilence(run);
        return {Verdict::Ok, core + identity(), {}};
    }

    // It has ended without an answer.
    Finding CoreReport::judgeSilence(const Run &run) const {
        const auto core = QStringLiteral("core: ") + shown(m_program);
        if (run.error.contains(QLatin1String("parent check"))) {
            return {Verdict::Failure, core + QStringLiteral(" refuses to run under this FenOsa") + run.reason(),
                    {QStringLiteral("FenOsa and FenOsaCore must come from the same release and sit in the same directory")}};
        }
        if (run.exitCode == 0 || run.error.contains(QLatin1String("FENOSA_CORE_SOCKET"))) {
            return {Verdict::Warning, withoutRightsChecks(core + QStringLiteral(" does not support --check (an older FenOsaCore?)")),
                    {QStringLiteral("install FenOsa and FenOsaCore from the same release")}};
        }
        return {Verdict::Failure, core + QStringLiteral(" exited with code %1").arg(run.exitCode) + run.reason(), wrongBuildFix()};
    }

    // As whom it runs, in brackets.
    QString CoreReport::identity() const {
        QStringList parts;
        for (const char *name : {"euid", "ruid"}) {
            if (const int id = number(name); id >= 0) parts << QStringLiteral("%1 %2").arg(QLatin1String(name), QString::number(id));
        }
        if (flag("setuid") == true) parts << QStringLiteral("setuid");
        if (const auto kernel = text("kernel"); !kernel.isEmpty()) parts << QStringLiteral("kernel ") + kernel;
        return parts.isEmpty() ? QString() : QStringLiteral(" (") + parts.join(QStringLiteral(", ")) + QLatin1Char(')');
    }

    std::optional<bool> CoreReport::flag(const char *name) const {
        const auto value = m_answers.value_or(QJsonObject()).value(QLatin1String(name));
        return value.isBool() ? std::optional(value.toBool()) : std::nullopt;
    }

    int CoreReport::number(const char *name) const {
        return m_answers.value_or(QJsonObject()).value(QLatin1String(name)).toInt(-1);
    }

    QString CoreReport::text(const char *name) const {
        return m_answers.value_or(QJsonObject()).value(QLatin1String(name)).toString();
    }
} // namespace Headless::Preflight
