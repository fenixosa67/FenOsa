// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

namespace Engine {
    // In what way this process runs. Set once, when the engine is created. What stands here holds for the program with a window.
    struct RuntimeOptions {
        bool headless = false;
        // Connect again to what was connected last. Off with --no-resume or FENOSA_RESUME.
        bool resume = true;
        // The system proxy may be touched at all.
        bool systemProxy = true;
        // If the Tun of the last session cannot be had, do not connect without it: report tun_unavailable and wait.
        bool tunRequired = false;
        // If the core has not yet said whether it has the rights for Tun, ask and wait. Else that counts as no.
        bool blockingPrivilegeCheck = true;
        // Load missing geoip.dat and geosite.dat without asking, and then try the start once more.
        bool geoAutoDownload = false;
        // --no-kill-switch: leave it off in this run. If the settings want it nevertheless, no profile starts until they are changed.
        bool killSwitchOverride = false;

        static RuntimeOptions Headless(bool resume, bool noKillSwitch = false) {
            return {.headless = true,
                    .resume = resume,
                    .systemProxy = false,
                    .tunRequired = true,
                    .blockingPrivilegeCheck = false,
                    .geoAutoDownload = true,
                    .killSwitchOverride = noKillSwitch};
        }
    };
}
