// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Report.h"

#include "include/engine/headless/Console.h"

namespace Headless::Preflight {
    namespace {
        QLatin1String tagOf(Verdict verdict) {
            switch (verdict) {
                case Verdict::Ok:
                    return QLatin1String("[ OK ] ");
                case Verdict::Warning:
                    return QLatin1String("[WARN] ");
                case Verdict::Failure:
                    return QLatin1String("[FAIL] ");
                case Verdict::Info:
                    break;
            }
            return QLatin1String("[INFO] ");
        }
    } // namespace

    void Report::add(const Finding &finding) {
        m_failures += finding.verdict == Verdict::Failure;
        m_warnings += finding.verdict == Verdict::Warning;
        printLine(tagOf(finding.verdict) + finding.text);
        for (const auto &fix : finding.fixes) printLine(QStringLiteral("       fix: ") + fix);
    }

    void Report::finish() const {
        const auto noun = m_warnings == 1 ? QStringLiteral("warning") : QStringLiteral("warnings");
        printLine(QStringLiteral("result: %1 failed, %2 %3").arg(QString::number(m_failures), QString::number(m_warnings), noun));
    }
} // namespace Headless::Preflight
