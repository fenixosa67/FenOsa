// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/BootHistory.h"

#include "include/base/Log.h"
#include "include/engine/app/ExitCodes.h"

#include <QDateTime>
#include <QDir>

#include <utility>

namespace Headless {
    namespace {
        constexpr qint64 steadySeconds = BootHistory::kSteadyMs / 1000;

        // The ends that a profile can bring about. All others come from outside, or from the listener of the API.
        bool mayBeTheProfile(int exitCode) {
            return exitCode == Engine::ExitCode::CoreGaveUp || exitCode == Engine::ExitCode::Stuck;
        }
    } // namespace

    BootHistory::BootHistory(const QString &configFolder)
        : m_path(QDir(configFolder).filePath(QStringLiteral("headless-state.json"))), m_record(BootRecord::read(m_path)),
          m_previousExit(std::exchange(m_record.lastExit, {})) {
        // If this run crashes, the next one must not take the old exit for ours.
        if (!m_previousExit.isEmpty()) save();
    }

    void BootHistory::beginBoot() {
        if (std::exchange(m_record.bootOpen, true)) m_record.addShakyBoot();
        if (watching()) {
            blame(QStringLiteral("The previous run ended"));
        } else {
            save();
        }
    }

    void BootHistory::coreIsSteady() {
        const bool wasOpen = std::exchange(m_record.bootOpen, false);
        if (std::exchange(m_record.shakyBoots, 0) > 0 || wasOpen) save();
    }

    int BootHistory::allowed(int wanted) {
        m_refused = false;
        if (wanted < 0) return -1;
        if (wanted != m_record.profile) {
            const bool forgetsAnother = m_record.profile >= 0;
            m_record.profile = wanted;
            m_record.strikes = 0;
            m_record.watchedSince.reset();
            if (forgetsAnother) save();
            return wanted;
        }
        m_refused = m_record.strikes >= BootRecord::kMostStrikes;
        if (!m_refused) return wanted;
        LOG_WARN(QStringLiteral("[Resume] not resuming profile %1: %2 boots in a row ended within %3 s of starting it; "
                                "start it once (fenosactl) to clear")
                     .arg(wanted)
                     .arg(m_record.strikes)
                     .arg(steadySeconds));
        return -1;
    }

    void BootHistory::watch(int profile) {
        if (profile < 0) return;
        if (std::exchange(m_record.profile, profile) != profile) m_record.strikes = 0;
        m_record.watchedSince = QDateTime::currentSecsSinceEpoch();
        save();
    }

    void BootHistory::unwatch() {
        if (!watching()) return;
        m_record.watchedSince.reset();
        save();
    }

    void BootHistory::coreDied() {
        if (watching()) blame(QStringLiteral("The core exited"));
    }

    void BootHistory::profileIsSteady(int profile) {
        if (profile < 0 || profile != m_record.profile) return;
        const bool wasBlamed = std::exchange(m_record.strikes, 0) > 0;
        const bool wasRefused = std::exchange(m_refused, false);
        if (!wasBlamed && !wasRefused && !watching()) return;
        m_record.watchedSince.reset();
        save();
        if (wasBlamed || wasRefused) {
            LOG_INFO(QStringLiteral("[Resume] Profile %1 ran for %2 s; its crash count is cleared.").arg(profile).arg(steadySeconds));
        }
    }

    void BootHistory::otherProfileStarted(int profile) {
        // The strikes stay in the file: they still hold for that profile.
        if (profile >= 0 && profile != m_record.profile) m_refused = false;
    }

    void BootHistory::noteExit(int code, const QString &reason) {
        m_record.lastExit = {{QStringLiteral("code"), code},
                             {QStringLiteral("reason"), reason},
                             {QStringLiteral("at"), QDateTime::currentSecsSinceEpoch()}};
        if (!mayBeTheProfile(code)) m_record.watchedSince.reset();
        save();
    }

    void BootHistory::blame(const QString &event) {
        m_record.addStrike();
        save();
        LOG_WARN(QStringLiteral("[Resume] %1 within %2 s of resuming profile %3 (%4 of %5 in a row).")
                     .arg(event)
                     .arg(steadySeconds)
                     .arg(m_record.profile)
                     .arg(m_record.strikes)
                     .arg(BootRecord::kMostStrikes));
    }
} // namespace Headless
