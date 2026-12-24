// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/preflight/Preflight.h"

#include "include/engine/app/ExitCodes.h"
#include "include/engine/headless/preflight/Checks.h"

namespace Headless::Preflight {
    namespace {
        // Users and scripts read the report from top to bottom, so the order stays.
        constexpr void (*allChecks[])(Survey &) = {
            checkBuild, checkFolder, checkOwner, checkSettings, checkTls, checkCore,
            checkTun, checkKillSwitch, checkPorts, checkNeighbours, checkSupervisor, checkDeviceId,
        };
    } // namespace

    int run(const Subject &subject) {
        Survey survey{.subject = subject, .report = {}, .owner = {}, .settings = {}, .core = {}};
        for (const auto check : allChecks) check(survey);
        survey.report.finish();
        return survey.report.hasFailures() ? Engine::ExitCode::Fatal : Engine::ExitCode::Ok;
    }
} // namespace Headless::Preflight
