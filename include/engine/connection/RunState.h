// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/Choices.h"

#include <QMutex>

#include <atomic>
#include <memory>

namespace Configs {
    class Profile;
}

namespace Engine {
    // Which profile runs, and which one a restarted core is to bring back. From any thread.
    class RunState {
    public:
        std::shared_ptr<Configs::Profile> running() const;
        // The running configuration has a Tun inbound, be it ours or one of a ready-made configuration.
        bool runningTun() const;
        void setRunning(const std::shared_ptr<Configs::Profile> &profile, bool tun);
        void clearRunning();

        // Set by a successful start and cleared by the user's stop. A crash leaves it, and so the profile comes back.
        int resumeTarget() const { return m_resumeTarget; }
        // remember: also for the next launch of the program. Of several such calls the last one counts.
        void setResumeTarget(int profileId, bool remember);
        // Only if it is still this profile; whether it was.
        bool clearResumeTargetIf(int profileId, bool remember);

    private:
        void rememberForNextLaunch(int profileId);

        mutable QMutex m_mutex;
        std::shared_ptr<Configs::Profile> m_running;
        bool m_tun = false;
        std::atomic<int> m_resumeTarget{Configs::NoProfileId};
        // Counts the calls that are to be remembered. Shared with them, as they can outlive this object.
        std::shared_ptr<std::atomic<quint64>> m_lastRemembered = std::make_shared<std::atomic<quint64>>(0);
    };
}
