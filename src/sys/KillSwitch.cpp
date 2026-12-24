// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/KillSwitch.hpp"

#include "include/base/Log.h"
#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/sys/CoreElevation.hpp"

#include <QTimer>

#include <chrono>
#include <future>
#include <memory>
#include <utility>

namespace Sys {
    namespace {
        // A guard that ended by itself is replaced at once, but not more often than this.
        constexpr int kGuardRestartMs = 30'000;

        std::atomic<quint16> guardedApiPort{0};
        // For the threads that must not be the ones to create it.
        std::atomic<KillSwitch *> theKillSwitch{nullptr};

        QString nameOfState(KillSwitch::State state) {
            switch (state) {
                case KillSwitch::State::Disabled: return QStringLiteral("disabled");
                case KillSwitch::State::Arming: return QStringLiteral("arming");
                case KillSwitch::State::Armed: return QStringLiteral("armed");
                case KillSwitch::State::Failed: return QStringLiteral("failed");
            }
            return QStringLiteral("unknown");
        }

        GuardFailure identityFailure(const QString &detail) {
            // The number is guard.GID.
            auto message = QStringLiteral("the core cannot adopt the kill-switch group 1950896719 here (it needs CAP_SETGID and that GID "
                                          "mapped in this user namespace); the kill switch keeps blocking traffic, and profiles stay "
                                          "refused until kill_switch is turned off");
            if (!detail.isEmpty()) message += QStringLiteral("; the core reported: ") + detail;
            return {GuardFailure::kUnsupported, message};
        }

        GuardFailure overrideFailure() {
            return {GuardFailure::kOverridden,
                    QStringLiteral("turned off for this run by --no-kill-switch (FENOSA_KILL_SWITCH); profiles stay refused until "
                                   "kill_switch is turned off")};
        }

        QString missingRightsText() {
#ifdef Q_OS_WIN
            if (CoreElevation::CurrentStatus() == CoreElevation::Status::Stale) {
                return KillSwitch::tr("FenOsa was updated: grant the core administrator rights again to turn the kill switch back on.");
            }
            return KillSwitch::tr("The kill switch needs the core to run as administrator.");
#else
            return KillSwitch::tr("The kill switch needs the core to have root privileges.");
#endif
        }
    }

    // Never deleted: a guard's QProcess would kill it on its way out, and then its rules stay.
    KillSwitch *KillSwitch::instance() {
        static auto *const self = [] {
            auto *created = new KillSwitch;
            theKillSwitch = created;
            return created;
        }();
        return self;
    }

    bool KillSwitch::BlocksAppTraffic() {
        const auto *self = theKillSwitch.load();
        if (self == nullptr) return false;
        const State state = self->state();
        return state == State::Armed || state == State::Arming;
    }

    // What the rest of the program asks

    bool KillSwitch::allowsStart() const {
        const State now = state();
        return now == State::Disabled || now == State::Armed;
    }

    bool KillSwitch::failedForPrivileges() const {
        return state() == State::Failed && m_failure.code == GuardFailure::kPrivilege;
    }

    bool KillSwitch::failedPersistently() const {
        return state() == State::Failed && m_failure.lasting();
    }

    bool KillSwitch::failedForIdentity() const {
        const bool hasGuard = m_armed != nullptr || m_coming != nullptr;
        return hasGuard && m_identityUnsupported && state() == State::Failed && m_failure.code == GuardFailure::kUnsupported;
    }

    QString KillSwitch::failureText() const {
        const auto &[code, message] = m_failure;
        if (code == GuardFailure::kOverridden) return message;
        if (code == GuardFailure::kUnsupported) {
            return message.isEmpty() ? tr("The kill switch is not supported on this system.") : message;
        }

        QString text;
        if (code == GuardFailure::kPrivilege) {
            text = missingRightsText();
            // The guard says the same in other words when the core has no rights.
            if (message.startsWith(u"the kill switch needs the core")) return text;
        } else if (code == GuardFailure::kTampered) {
            text = tr("Another program removed the kill switch rules or disabled the system firewall.");
        } else if (code == GuardFailure::kConfig) {
            text = tr("The kill switch rejected its settings.");
        } else {
            text = tr("The kill switch process stopped unexpectedly.");
        }
        if (message.isEmpty()) return text;
        return text + "\n\n" + tr("Details: %1").arg(message);
    }

    // What makes it change

    void KillSwitch::noteIdentityUnsupported(const QString &detail) {
        m_identityDetail = detail;
        m_identityUnsupported = true;
        apply();
    }

    void KillSwitch::SetApiPort(quint16 port) {
        if (guardedApiPort.exchange(port) == port) return;
        // Without an instance there is no guard yet, and the first one gets the new port anyway.
        auto *self = theKillSwitch.load();
        if (self != nullptr) QMetaObject::invokeMethod(self, &KillSwitch::onApiPortChanged, Qt::QueuedConnection);
    }

    void KillSwitch::onApiPortChanged() {
        // With the identity problem the state says Failed while the guard works, and that one needs the port as well.
        const bool isOn = BlocksAppTraffic() || m_armed != nullptr || m_coming != nullptr;
        // On the way out the API closes before the kill switch does. A new guard would be of no use then.
        if (isOn && !Configs::Settings().prepare_exit) apply();
    }

    void KillSwitch::apply() {
        if (m_isShutDown) return;
        if (!Configs::Settings().kill_switch) {
            m_identityUnsupported = false;
            m_identityDetail.clear();
            dropGuards();
            if (state() != State::Disabled) LogForUser(tr("[Kill switch] Off."));
            setState(State::Disabled);
            settle();
            return;
        }
        if (m_isOverridden) {
            dropGuards();
            if (state() == State::Failed && m_failure == overrideFailure()) settle();
            else fail(overrideFailure());
            return;
        }
        if (m_identityUnsupported && state() == State::Armed) failForIdentity();

        GuardRules wanted = GuardRules::fromSettings(guardedApiPort);
        if (m_coming != nullptr && m_coming->rules().json == wanted.json) return;
        if (m_armed == nullptr || m_armed->rules().json != wanted.json) {
            startGuard(std::move(wanted));
        } else if (m_coming != nullptr) {
            // The settings were changed and changed back before the new guard was ready.
            dropGuard(m_coming);
            settle();
        }
    }

    void KillSwitch::whenSettled(QObject *context, std::function<void(bool armed)> callback) {
        if (state() == State::Arming) m_waiters.append({context, false, std::move(callback)});
        else callback(state() == State::Armed);
    }

    bool KillSwitch::permitExtraCore(const QString &path) {
#ifdef Q_OS_WIN
        if (state() == State::Disabled) return true;
        // Shared with the answer, which can come when nobody waits here any longer.
        const auto promise = std::make_shared<std::promise<bool>>();
        auto answer = promise->get_future();
        runOnUiThread([this, path, promise] { permit(path, [promise](bool permitted) { promise->set_value(permitted); }); });
        if (answer.wait_for(std::chrono::seconds(15)) != std::future_status::ready) return false;
        try {
            return answer.get();
        } catch (const std::future_error &) {
            return false; // shutdown() has forgotten the question
        }
#else
        Q_UNUSED(path)
        return true;
#endif
    }

    void KillSwitch::permit(const QString &path, std::function<void(bool permitted)> answer) {
        const auto isPermitted = [this, path] { return m_armed != nullptr && m_armed->rules().permit(path); };
        if (state() == State::Disabled || isPermitted()) {
            answer(true);
            return;
        }
        auto &settings = Configs::Settings();
        if (!settings.extraCorePaths.contains(path)) {
            settings.extraCorePaths << path;
            settings.Save();
        }
        LogForUser(tr("[Kill switch] Allowing the extra core %1.").arg(GuardRules::nativePath(path)));
        apply();
        if (m_coming == nullptr) {
            answer(state() == State::Armed && isPermitted());
            return;
        }
        // The state alone says nothing: the old guard keeps it Armed while the new one is on its way.
        m_waiters.append({this, true, [isPermitted, answer = std::move(answer)](bool armed) { answer(armed && isPermitted()); }});
    }

    void KillSwitch::shutdown() {
        if (std::exchange(m_isShutDown, true)) return;
        m_waiters.clear();
        m_armed = nullptr;
        m_coming = nullptr;
        // Also those that were closed earlier and are still busy with their rules.
        KillSwitchGuard::closeAndWait(findChildren<KillSwitchGuard *>(Qt::FindDirectChildrenOnly));
    }

    // Guards

    void KillSwitch::startGuard(GuardRules rules) {
        dropGuard(m_coming);
        auto *guard = new KillSwitchGuard(std::move(rules), m_armed != nullptr, this);
        connect(guard, &KillSwitchGuard::ready, this, [this, guard] { onReady(guard); });
        connect(guard, &KillSwitchGuard::failed, this, [this, guard](const GuardFailure &failure) { onFailed(guard, failure); });
        m_coming = guard;
        LOG_INFO("kill switch: starting a guard with " + QString::fromUtf8(guard->order()));
        // Before start(), which can already fail and then says so in the state.
        if (m_armed == nullptr && !m_identityUnsupported) setState(State::Arming);
        guard->start();
    }

    void KillSwitch::dropGuard(KillSwitchGuard *&guard) {
        if (auto *const dropped = std::exchange(guard, nullptr)) dropped->close();
    }

    void KillSwitch::dropGuards() {
        dropGuard(m_coming);
        dropGuard(m_armed);
    }

    void KillSwitch::onReady(KillSwitchGuard *guard) {
        if (guard != m_coming) return;
        const bool isFirst = m_armed == nullptr;
        // Only now: until this moment the old guard's rules were the ones in force.
        dropGuard(m_armed);
        m_armed = guard;
        m_coming = nullptr;
        LOG_INFO("kill switch: armed with " + QString::fromUtf8(m_armed->rules().json));
        LogForUser(isFirst ? tr("[Kill switch] On: only traffic through FenOsa can leave this device.")
                            : tr("[Kill switch] New settings applied."));
        if (m_identityUnsupported) {
            failForIdentity();
            return;
        }
        setState(State::Armed);
        settle();
    }

    void KillSwitch::onFailed(const KillSwitchGuard *guard, const GuardFailure &failure) {
        if (guard == m_armed) {
            m_armed = nullptr;
            onProtectionLost(failure);
        } else if (guard == m_coming) {
            m_coming = nullptr;
            onArmingFailed(failure);
        }
    }

    void KillSwitch::onArmingFailed(const GuardFailure &failure) {
        LOG_ERROR(QStringLiteral("kill switch: arming failed (%1): %2").arg(failure.code, failure.message));
        if (m_armed == nullptr) {
            fail(failure);
            return;
        }
        LogForUser(tr("[Kill switch] The new settings could not be applied, the previous ones stay in force: %1").arg(failure.message));
        if (!failure.lasting()) {
            QTimer::singleShot(kGuardRestartMs, this, [this] {
                const bool isStillWanted = m_armed != nullptr && m_coming == nullptr && !Configs::Settings().prepare_exit;
                if (isStillWanted) apply(); // does nothing when the settings are back to those of the old guard
            });
        }
        settle();
    }

    void KillSwitch::onProtectionLost(const GuardFailure &failure) {
        LOG_ERROR(QStringLiteral("kill switch: protection lost (%1): %2").arg(failure.code, failure.message));
        LogForUser(tr("[Kill switch] Protection lost: %1").arg(failure.message));
        if (m_isShutDown) return;
        if (!Configs::Settings().kill_switch) {
            apply();
            return;
        }
        if (m_coming != nullptr) {
            if (!m_identityUnsupported) setState(State::Arming);
            settle();
            return;
        }
        const bool isTooSoon = m_sinceRestart.isValid() && !m_sinceRestart.hasExpired(kGuardRestartMs);
        if (failure.lasting() || isTooSoon) {
            fail(failure);
            return;
        }
        m_sinceRestart.start();
        LogForUser(tr("[Kill switch] Starting it again..."));
        startGuard(GuardRules::fromSettings(guardedApiPort));
    }

    // State

    void KillSwitch::setState(State state) {
        if (state != State::Failed) m_failure = {};
        if (m_state.exchange(state) == state) return;
        LOG_INFO("kill switch: " + nameOfState(state));
        emit stateChanged();
    }

    void KillSwitch::fail(const GuardFailure &failure) {
        m_failure = failure;
        LogForUser(tr("[Kill switch] Not active: %1").arg(failure.message.isEmpty() ? failure.code : failure.message));
        setState(State::Failed);
        settle();
    }

    void KillSwitch::failForIdentity() {
        const auto failure = identityFailure(m_identityDetail);
        if (state() != State::Failed || m_failure != failure) {
            m_failure = failure;
            // fail() would say "Not active", and that is wrong here: the guard blocks.
            LogForUser(QStringLiteral("[Kill switch] Profiles refused (%1): %2").arg(failure.code, failure.message));
            setState(State::Failed);
        }
        settle();
    }

    void KillSwitch::settle() {
        // Out of the member first: a callback may well ask to be called again.
        for (auto &waiter : std::exchange(m_waiters, {})) {
            const bool hasToWait = waiter.forNewGuard ? m_coming != nullptr : state() == State::Arming;
            if (hasToWait) m_waiters.append(std::move(waiter));
            else if (!waiter.context.isNull()) waiter.callback(state() == State::Armed);
        }
    }
}
