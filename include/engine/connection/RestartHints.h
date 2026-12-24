// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EngineTypes.h"

#include <QList>

namespace Engine {
    // The changes that the running profile does not have yet, for «restart to apply». Each knows when it was last noted, so a
    // start drops only those that its configuration already contains.
    class RestartHints {
    public:
        using Moment = quint64;

        // Whether the list of reasons has changed; the same for the rest.
        bool note(RestartReason reason);
        bool forget() { return forgetUntil(m_now); }
        bool forgetUntil(Moment moment);

        Moment now() const { return m_now; }
        bool isEmpty() const { return m_hints.isEmpty(); }
        QList<RestartReason> reasons() const;

    private:
        struct Hint {
            RestartReason reason;
            Moment noted;
        };
        QList<Hint> m_hints; // in the order the reasons first came up
        Moment m_now = 0;
    };
}
