// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/AssetUpdates.h"

#include "include/api/RPC.h"
#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/engine/ThreadCheck.h"

#include <atomic>

namespace Engine::AssetUpdates {
    namespace {
        std::atomic<bool> ruleSetsUpdating{false};

        RuleSetResult askForRuleSets() {
            RuleSetResult result;
            const auto text = API::defaultClient->UpdateRuleSets(&result.coreReachable, &result.updated);
            if (!result.coreReachable) {
                result.updated = 0;
                result.error = text;
            } else if (text.trimmed() == "no instance is running") { // from core/internal/rpc/rulesets.go
                result.notRunning = true;
                result.updated = 0;
                result.error = text.trimmed();
            } else {
                for (const auto &line : text.split('\n')) {
                    if (const auto failure = line.trimmed(); !failure.isEmpty()) result.failures << failure;
                }
            }
            return result;
        }

        void logRuleSetResult(const RuleSetResult &result) {
            if (!result.coreReachable) return;
            if (result.notRunning) {
                LogForUser(QStringLiteral("[Rule-sets] Not updated: no profile is running."));
                return;
            }
            const auto summary = QStringLiteral("[Rule-sets] %1 refreshed, %2 failed").arg(result.updated).arg(result.failures.size());
            LogForUser((QStringList{summary} + result.failures).join("\n"));
        }
    }

    bool UpdateRuleSets(const std::function<void(const RuleSetResult &)> &done) {
        ENGINE_CHECK_MAIN_THREAD();
        if (ruleSetsUpdating.exchange(true)) return false;
        runOnNewThread([done] {
            const auto result = askForRuleSets();
            logRuleSetResult(result);
            runOnUiThread([done, result] {
                ruleSetsUpdating = false;
                if (done) done(result);
            });
        });
        return true;
    }
}
