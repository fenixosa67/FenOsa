// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/supervisor/RestartPolicy.h"

#include <algorithm>
#include <utility>

namespace Engine {
    void RestartPolicy::noteExit(std::optional<qint64> servedMs, qint64 now) {
        m_suspectsProfile = false;
        if (!servedMs) {
            ++m_failures;
            ++m_failedStarts;
            return;
        }
        // It worked for a while, so this is not one more failure of the same row.
        m_failures = *servedMs >= stableMs ? 1 : m_failures + 1;
        const auto before = std::exchange(m_lastCrash, now);
        m_suspectsProfile = before && now - *before < suspicionMs;
        if (m_suspectsProfile) m_lastCrash.reset(); // the next one is judged without these two
    }

    void RestartPolicy::startOver() {
        m_failures = 0;
        m_failedStarts = 0;
    }

    bool RestartPolicy::givesUp(bool hasProfile) const {
        return neverConnects() || (!hasProfile && m_failures >= giveUpAfter);
    }

    int RestartPolicy::delayMs() const {
        constexpr int doublings = 6;
        return std::min(firstDelayMs << std::clamp(m_failures - 1, 0, doublings), longestDelayMs);
    }
}
