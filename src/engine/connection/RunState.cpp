// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/connection/RunState.h"

#include "include/base/Threads.h"
#include "include/database/DatabaseManager.h"
#include "include/database/entities/Profile.h"

#include <QMutexLocker>

namespace Engine {
    std::shared_ptr<Configs::Profile> RunState::running() const {
        const QMutexLocker lock(&m_mutex);
        return m_running;
    }

    bool RunState::runningTun() const {
        const QMutexLocker lock(&m_mutex);
        return m_tun;
    }

    void RunState::setRunning(const std::shared_ptr<Configs::Profile> &profile, bool tun) {
        const QMutexLocker lock(&m_mutex);
        m_running = profile;
        m_tun = profile != nullptr && tun;
    }

    void RunState::clearRunning() {
        setRunning(nullptr, false);
    }

    void RunState::setResumeTarget(int profileId, bool remember) {
        m_resumeTarget = profileId;
        if (remember) rememberForNextLaunch(profileId);
    }

    bool RunState::clearResumeTargetIf(int profileId, bool remember) {
        int expected = profileId;
        if (!m_resumeTarget.compare_exchange_strong(expected, Configs::NoProfileId)) return false;
        if (remember) rememberForNextLaunch(Configs::NoProfileId);
        return true;
    }

    void RunState::rememberForNextLaunch(int profileId) {
        const quint64 mine = ++*m_lastRemembered;
        runOnUiThread([last = m_lastRemembered, mine, profileId] {
            auto &settings = Configs::Settings();
            if (*last != mine || settings.noSave) return;
            settings.remember_id = profileId;
            settings.Save();
        });
    }
}
