// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/SettingsValues.h"
#include "include/engine/headless/preflight/CoreReport.h"
#include "include/engine/headless/preflight/Owner.h"
#include "include/engine/headless/preflight/Preflight.h"
#include "include/engine/headless/preflight/Report.h"

namespace Headless::Preflight {
    // What the checks write to, and what the later ones know from the earlier ones.
    struct Survey {
        const Subject &subject;
        Report report;
        Owner owner;
        Configs::SettingsValues settings; // the defaults when they cannot be read
        CoreReport core;
    };

    // How long the owner of the data folder may take for an answer.
    inline constexpr int ownerAnswerMs = 2000;

    // One for each subject, in a file of its own. They run in the order of the table in Preflight.cpp.
    void checkBuild(Survey &survey);
    void checkFolder(Survey &survey);
    void checkOwner(Survey &survey);       // fills in owner
    void checkSettings(Survey &survey);    // fills in settings
    void checkTls(Survey &survey);
    void checkCore(Survey &survey);        // fills in core
    void checkTun(Survey &survey);         // RightsChecks.cpp
    void checkKillSwitch(Survey &survey);  // RightsChecks.cpp
    void checkPorts(Survey &survey);       // and the key of the API
    void checkNeighbours(Survey &survey);  // other programs on this computer
    void checkSupervisor(Survey &survey);
    void checkDeviceId(Survey &survey);
} // namespace Headless::Preflight
