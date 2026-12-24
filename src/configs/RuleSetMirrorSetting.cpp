// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/RuleSetMirror.h"

#include "include/database/DatabaseManager.h"

namespace Configs {
    QString OnMirror(const QString &url) { return OnMirror(url, static_cast<Mirror>(dataManager->settingsRepo->ruleset_mirror)); }
}
