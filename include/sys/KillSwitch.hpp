// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/sys/KillSwitchGuard.h"

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

#include <atomic>
#include <functional>

namespace Sys {
    // Keeps traffic that bypasses FenOsa from leaving this device while kill_switch is on. The rules belong to a guard process; this
    // class sees to it that there is one with the present settings. New settings mean a new guard, and the old one stays until the
    // new one is ready, so there is no moment without rules.
    // UI thread only, except where something else is said.
    class KillSwitch : public QObject {
        Q_OBJECT

    public:
        enum class State { Disabled, Arming, Armed, Failed };

        // The core leaves with this code when it was given FENOSA_GUARD but cannot join the guard's group: it lacks CAP_SETGID, or the
        // group has no number in this user namespace. The same as guard.IdentityExitCode in core/internal/guard/guard.go.
        static constexpr int kCoreIdentityExitCode = 86;

        // Lives as long as the process. The first call has to come from the UI thread.
        static KillSwitch *instance();

        // Any thread. The app's own direct requests would be dropped now.
        static bool BlocksAppTraffic();

        // Any thread. The port of the remote API, 0 while it does not listen. A guard lets the answers from there out, or the kill
        // switch would cut the API off.
        static void SetApiPort(quint16 port);

        [[nodiscard]] State state() const { return m_state; } // any thread
        [[nodiscard]] bool allowsStart() const;

        [[nodiscard]] QString failureCode() const { return m_failure.code; }
        [[nodiscard]] QString failureText() const;
        [[nodiscard]] bool failedForPrivileges() const;
        // A new guard would not help as long as nothing changes.
        [[nodiscard]] bool failedPersistently() const;
        // Only the core's group is the problem: profiles are refused, but a guard is there and blocks.
        [[nodiscard]] bool failedForIdentity() const;

        // Any thread. Cores are then started without FENOSA_GUARD.
        [[nodiscard]] bool identityUnsupported() const { return m_identityUnsupported; }
        // A core has left with kCoreIdentityExitCode. Until kill_switch is turned off the state is Failed ("unsupported") from now
        // on, even though the guard goes on blocking. Not saved.
        void noteIdentityUnsupported(const QString &detail);

        // --no-kill-switch, before the first apply(). Fails closed: with kill_switch on, the state is Failed ("overridden") and
        // profiles are refused, but the API can be reached and turn the setting off. Not saved.
        void setOverride(bool overridden) { m_isOverridden = overridden; }

        // Brings the guard in line with the settings.
        void apply();

        // Calls back when the state is no longer Arming, which can be at once. Forgotten when context is gone.
        void whenSettled(QObject *context, std::function<void(bool armed)> callback);

        // Worker threads only: waits until the guard lets this program through, or cannot. Always true off Windows.
        bool permitExtraCore(const QString &path);

        // Closes all guards, waits for them, and does nothing any more afterwards.
        void shutdown();

    signals:
        void stateChanged();

    private:
        struct Waiter {
            QPointer<QObject> context;
            bool forNewGuard; // until none is on its way, instead of until the state is settled
            std::function<void(bool armed)> callback;
        };

        KillSwitch() = default;

        void startGuard(GuardRules rules);
        void dropGuard(KillSwitchGuard *&guard);
        void dropGuards();
        void onReady(KillSwitchGuard *guard);
        void onFailed(const KillSwitchGuard *guard, const GuardFailure &failure);
        void onArmingFailed(const GuardFailure &failure);
        void onProtectionLost(const GuardFailure &failure);
        void onApiPortChanged();

        void setState(State state);
        void fail(const GuardFailure &failure);
        void failForIdentity();
        void settle();
        void permit(const QString &path, std::function<void(bool permitted)> answer);

        std::atomic<State> m_state = State::Disabled;
        GuardFailure m_failure; // empty unless Failed
        KillSwitchGuard *m_armed = nullptr;
        KillSwitchGuard *m_coming = nullptr; // started, not ready yet
        QList<Waiter> m_waiters;
        QElapsedTimer m_sinceRestart;
        std::atomic<bool> m_identityUnsupported = false;
        QString m_identityDetail;
        bool m_isOverridden = false;
        bool m_isShutDown = false;
    };
}
