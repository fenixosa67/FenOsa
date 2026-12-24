// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QtTypes>

#include <optional>

namespace Engine {
    // When a core that went down by itself is started again, and when no more. Knows nothing of processes or clocks: it is
    // told of every such exit, with the time in milliseconds.
    class RestartPolicy {
    public:
        static constexpr int giveUpAfter = 5;
        static constexpr int stableMs = 60 * 1000;
        static constexpr int firstDelayMs = 500;
        static constexpr int longestDelayMs = 30 * 1000;
        static constexpr int suspicionMs = 10 * 1000;

        // servedMs: how long it was connected; none for a core that never got that far.
        void noteExit(std::optional<qint64> servedMs, qint64 now);
        // A core is up and has told its rights.
        void noteServing() { m_failedStarts = 0; }
        // Somebody asked for a restart, which is a new beginning.
        void startOver();

        // Two connected cores went down shortly after one another: the profile they ran may be the reason.
        bool suspectsProfile() const { return m_suspectsProfile; }
        // hasProfile: the next core would have a profile to start, and so a purpose.
        bool givesUp(bool hasProfile) const;
        bool neverConnects() const { return m_failedStarts >= giveUpAfter; }
        // Longer with each failure.
        int delayMs() const;

        int failures() const { return m_failures; }
        int failedStarts() const { return m_failedStarts; }

    private:
        int m_failures = 0;
        int m_failedStarts = 0; // of those the last ones in a row that never connected
        std::optional<qint64> m_lastCrash; // of a connected core
        bool m_suspectsProfile = false;
    };
}
