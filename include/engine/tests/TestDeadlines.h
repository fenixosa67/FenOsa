// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

class QString;

namespace libcore { struct SpeedTestRequest; }

namespace Engine::Measuring {
    struct TestTarget;

    // How long a call to the core may take, in ms. It answers when a whole box is done, so this is the slowest that a box with
    // working software can be. Giving up earlier would leave the core testing under names that the next batch uses again.
    int UrlDeadlineMs(const TestTarget &target);
    int ExitDeadlineMs(const TestTarget &target, const QString &provider);
    int SpeedDeadlineMs(const libcore::SpeedTestRequest &request);
}
