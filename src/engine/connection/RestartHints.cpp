// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/connection/RestartHints.h"

#include <algorithm>

namespace Engine {
    bool RestartHints::note(RestartReason reason) {
        ++m_now;
        const auto known = std::ranges::find(m_hints, reason, &Hint::reason);
        if (known != m_hints.end()) {
            known->noted = m_now;
            return false;
        }
        m_hints.append({reason, m_now});
        return true;
    }

    bool RestartHints::forgetUntil(Moment moment) {
        return m_hints.removeIf([moment](const Hint &hint) { return hint.noted <= moment; }) > 0;
    }

    QList<RestartReason> RestartHints::reasons() const {
        QList<RestartReason> reasons;
        for (const auto &hint : m_hints) reasons << hint.reason;
        return reasons;
    }
}
