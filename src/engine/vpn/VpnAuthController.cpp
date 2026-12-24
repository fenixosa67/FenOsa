// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/vpn/VpnAuthController.h"

#include "include/api/RPC.h"
#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/configs/outbounds/openconnect.h"
#include "include/configs/outbounds/openvpn.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/engine/EngineControl.h"
#include "include/engine/EnginePolicy.h"
#include "include/engine/EngineText.h"
#include "include/engine/Lifecycle.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/vpn/VpnEndpoints.h"
#include "include/engine/vpn/VpnReport.h"
#include "include/engine/vpn/VpnSavedAnswer.h"
#include "include/session/Credentials.h"
#include "include/session/Running.h"

#include <QDateTime>
#include <QPointer>
#include <QStringList>

#include <algorithm>
#include <limits>
#include <utility>

namespace Engine {
    namespace {
        constexpr int lookEveryMs = 2000;
        // How often each of them is tried before a person is asked, or nobody any more.
        constexpr int mostRejectedCodes = 3;
        constexpr int mostRestarts = 3;
        constexpr int mostQuestions = 3;
        constexpr qint64 restartPauseSeconds = 20;
        // While OpenVPN renews its keys it stays connected with the old ones, also when the new sign-in is refused. Only a
        // connection that has outlived the last refusal by this much shows that it is over.
        constexpr qint64 settledSeconds = 60;

        const QLatin1String exitTag("proxy");

        qint64 nowSeconds() { return QDateTime::currentSecsSinceEpoch(); }

        QString challengeKey(const QString &tag, const QString &id) {
            constexpr QChar unitSeparator(0x1F);
            return tag + unitSeparator + id;
        }

        QString joinedFirst(const QStringList &parts, qsizetype count, const QString &separator) {
            return parts.first(std::min(count, parts.size())).join(separator);
        }
    }

    VpnAuthController::VpnAuthController(const PolicyRef &policy, EngineControl *control, QObject *parent)
        : QObject(parent), m_policy(policy), m_control(control) {
        m_lookTimer.setInterval(lookEveryMs);
        connect(&m_lookTimer, &QTimer::timeout, this, &VpnAuthController::look);
        connect(m_control, &EngineControl::startFinished, this, [this](quint64 serial, int profileId, StartOutcome, const QString &) {
            if (m_restartSerial == 0 || serial != m_restartSerial) return;
            m_restartSerial = 0;
            // The start was refused before it came to stop the profile.
            if (m_restartingId == profileId) m_restartingId = -1;
        });
    }

    // ---- Beginning and end of a run

    void VpnAuthController::beginRun() {
        ++m_run;
        m_endpoints.clear();
        m_lastStates.clear();
        m_asked.clear();
        for (auto *timer : std::as_const(m_cancelTimers)) {
            timer->stop();
            timer->deleteLater();
        }
        m_cancelTimers.clear();
        m_pending.clear();
        m_shown = {};
        m_authFailed = false;
        m_offeredRestart = false;
        emit endpointStatusChanged({}, {}, false);
    }

    void VpnAuthController::noteRunStarted() {
        beginRun();
        m_lookTimer.start();
    }

    void VpnAuthController::noteRunStopped(int profileId, bool manual, bool switching) {
        // The user can also stop it while that restart waits, which ends the recovery.
        const bool isOwnRestart = std::exchange(m_restartingId, -1) == profileId && switching;
        if (manual && !isOwnRestart) {
            for (const auto &[id, recovery] : std::as_const(m_recoveries).asKeyValueRange()) {
                if (recovery.questions > 0) Session::ForgetTypedCredentials(id);
            }
            m_recoveries.clear();
            m_restartedAt = 0;
        }
        m_lookTimer.stop();
        beginRun();
        Stats::SetVpnEndpointProfiles({});
        Session::ClearRunning();
        m_policy->vpnChallengesCleared();
    }

    // ---- The endpoints, as the core sees them

    void VpnAuthController::look() {
        if (Lifecycle::ResumeTargetId() < 0 || std::exchange(m_isLooking, true)) return;
        runOnNewThread([this, run = m_run] {
            const auto report = AskForVpnReport();
            runOnUiThread([this, run, report] {
                m_isLooking = false;
                if (m_lookTimer.isActive()) onReport(run, report);
            });
        });
    }

    void VpnAuthController::onReport(quint64 run, const VpnReport &report) {
        if (run != m_run) return; // the endpoints of the one before
        // It tells of every such endpoint, also those of a custom configuration: with none there is nothing to watch.
        if (report.isAnswered && report.endpoints.isEmpty()) return m_lookTimer.stop();
        showStates(report.endpoints);
        m_pending.clear();
        for (const auto &challenge : report.challenges) {
            if (!answersItself(challenge)) ask(challenge);
        }
        for (const auto &endpoint : report.endpoints) {
            if (endpoint.authFailed) onRefusedSignIn(endpoint);
        }
    }

    void VpnAuthController::noteConnected(const QString &tag) {
        const qint64 settled = nowSeconds() - settledSeconds;
        if (const auto endpoint = m_endpoints.find(tag); endpoint != m_endpoints.end() && endpoint->rejectedAt <= settled) {
            endpoint->rejectedCodes = 0;
        }
        const auto recovery = m_recoveries.find(Stats::VpnEndpointProfileID(tag));
        if (recovery != m_recoveries.end() && m_restartedAt <= settled) recovery->restarts = 0;
    }

    void VpnAuthController::showStates(const QList<VpnEndpointState> &states) {
        m_authFailed = std::ranges::any_of(states, &VpnEndpointState::authFailed);
        Shown shown;
        QHash<QString, QString> lastStates;
        QStringList troubles, details;
        bool isProblem = false;
        for (const auto &endpoint : states) {
            const QString name = Stats::VpnEndpointDisplayName(endpoint.tag);
            const QString text = Stats::VpnExitStateText(endpoint.state, endpoint.error);
            if (endpoint.tag == exitTag) shown.exitState = text;
            const QString before = m_lastStates.value(endpoint.tag);
            if (!before.isEmpty() && before != endpoint.state) LogForUser(EngineText::tr("[VPN] %1: %2").arg(name, text));
            lastStates.insert(endpoint.tag, endpoint.state);

            if (endpoint.connected) {
                noteConnected(endpoint.tag);
                continue;
            }
            isProblem |= endpoint.authFailed || endpoint.state == QLatin1String("error");
            const QString state = Stats::VpnStateText(endpoint.state);
            troubles << QStringLiteral("%1: %2").arg(name, state);
            details << QStringLiteral("%1: %2").arg(name, endpoint.error.isEmpty() ? state : endpoint.error);
        }
        m_lastStates = lastStates;

        constexpr qsizetype mostTroubles = 2;
        constexpr qsizetype mostDetails = 3;
        if (!troubles.isEmpty()) {
            shown.summary = (isProblem ? EngineText::tr("VPN endpoint problem") : EngineText::tr("VPN endpoint")) + ": " +
                            joinedFirst(troubles, mostTroubles, QStringLiteral("; "));
            if (troubles.size() > mostTroubles) shown.summary += QStringLiteral(" (+%1)").arg(troubles.size() - mostTroubles);
        }
        shown.detail = joinedFirst(details, mostDetails, QStringLiteral(" | "));
        if (shown == m_shown) return;
        m_shown = shown;
        emit endpointStatusChanged(shown.summary, shown.detail, isProblem);
        emit exitStateChanged();
    }

    // ---- Challenges

    bool VpnAuthController::answersItself(const VpnAuthChallenge &challenge) {
        const QString tag = challenge.endpointTag;
        if (challenge.id.isEmpty() || m_control->runningSnapshot() == nullptr) return false;
        if (m_endpoints[tag].isBeingAnswered) return true;
        const auto profile = Configs::dataManager->profilesRepo->GetProfile(Stats::VpnEndpointProfileID(tag));
        if (profile == nullptr) return false;
        const VpnSavedAnswer saved(*profile);
        if (!saved.fits(challenge)) return false;

        const bool wasRefused = !challenge.error.isEmpty();
        if (wasRefused) {
            if (m_endpoints[tag].rejectedCodes >= mostRejectedCodes) return false;
            // The clock still gives the code that was refused: wait for the next.
            if (const QString code = saved.codeOfNow(); !code.isEmpty() && code == m_endpoints[tag].lastCode) return true;
        }
        const QString code = saved.takeCode();
        if (code.isEmpty()) return false;

        auto &endpoint = m_endpoints[tag];
        if (wasRefused) {
            ++endpoint.rejectedCodes;
            endpoint.rejectedAt = nowSeconds();
        }
        endpoint.lastCode = code;
        endpoint.isBeingAnswered = true;
        const QString name = Stats::VpnEndpointDisplayName(tag);
        runOnNewThread([this, run = m_run, tag, id = challenge.id, name, reply = saved.with(challenge, code)] {
            bool isAnswered = false;
            const QString error = API::defaultClient->SubmitVPNChallenge(&isAnswered, tag, id, reply.username, reply.password,
                                                                         reply.secret, reply.formValues);
            runOnUiThread([=, this] {
                if (run == m_run) m_endpoints[tag].isBeingAnswered = false;
                if (!isAnswered) {
                    LogForUser(EngineText::tr("[VPN] %1: the core did not answer the sign-in prompt.").arg(name));
                } else if (!error.isEmpty()) {
                    LogForUser(EngineText::tr("[VPN] %1: could not answer the sign-in prompt: %2").arg(name, error));
                } else {
                    LogForUser(EngineText::tr("[VPN] %1: signed in again with a new one-time code.").arg(name));
                }
            });
        });
        return true;
    }

    void VpnAuthController::ask(const VpnAuthChallenge &challenge) {
        if (challenge.id.isEmpty()) return;
        m_pending << challenge;
        // One at a time; this one comes up again with the next look.
        if (m_policy->vpnPromptOpen()) return;
        const QString key = challengeKey(challenge.endpointTag, challenge.id);
        if (m_asked.contains(key)) return;
        m_asked.insert(key);
        m_policy->vpnChallenge(challenge);
    }

    void VpnAuthController::answer(const QString &endpointTag, const QString &challengeId, const VpnAuthAnswer &reply,
                                   const std::function<void(const QString &)> &done) {
        ENGINE_CHECK_MAIN_THREAD();
        runOnNewThread([=] {
            bool isAnswered = false;
            const QString error = API::defaultClient->SubmitVPNChallenge(&isAnswered, endpointTag, challengeId, reply.username,
                                                                         reply.password, reply.secret, reply.formValues);
            if (done) runOnUiThread([done, error] { done(error); });
        });
    }

    void VpnAuthController::cancel(const QString &endpointTag, const QString &challengeId) {
        ENGINE_CHECK_MAIN_THREAD();
        runOnNewThread([=] {
            bool isAnswered = false;
            API::defaultClient->CancelVPNChallenge(&isAnswered, endpointTag, challengeId);
        });
    }

    void VpnAuthController::cancelAtDeadline(const VpnAuthChallenge &challenge, int capSec) {
        ENGINE_CHECK_MAIN_THREAD();
        const QString tag = challenge.endpointTag;
        const QString id = challenge.id;
        const QString key = challengeKey(tag, id);
        if (id.isEmpty() || m_cancelTimers.contains(key)) return;

        qint64 seconds = std::max(capSec, 0);
        if (challenge.deadline > 0) seconds = std::clamp<qint64>(challenge.deadline - nowSeconds(), 0, seconds);
        auto *timer = new QTimer(this);
        m_cancelTimers.insert(key, timer);
        timer->setSingleShot(true);
        connect(timer, &QTimer::timeout, this, [this, tag, id, key, timer] {
            m_cancelTimers.remove(key);
            timer->deleteLater();
            const bool isPending = std::ranges::any_of(m_pending, [&](const VpnAuthChallenge &c) { return c.endpointTag == tag && c.id == id; });
            if (!isPending) return;
            LogForUser(QStringLiteral("[VPN] %1: sign-in prompt cancelled at its deadline").arg(Stats::VpnEndpointDisplayName(tag)));
            cancel(tag, id);
        });
        timer->start(static_cast<int>(std::min<qint64>(seconds * 1000, std::numeric_limits<int>::max())));
    }

    // ---- Refused sign-ins

    bool VpnAuthController::isRunning(int profileId) const {
        const auto running = m_control->runningSnapshot();
        return running != nullptr && running->id == profileId;
    }

    void VpnAuthController::onRefusedSignIn(const VpnEndpointState &endpoint) {
        const int profileId = Stats::VpnEndpointProfileID(endpoint.tag);
        const QString key = challengeKey(endpoint.tag, QStringLiteral("auth-failed"));
        if (profileId < 0 || m_asked.contains(key) || m_policy->vpnPromptOpen() || m_control->runningSnapshot() == nullptr) return;
        const auto profile = Configs::dataManager->profilesRepo->GetProfile(profileId);
        if (profile == nullptr) return;
        const auto *openVpn = profile->OpenVPN();
        const auto *openConnect = profile->OpenConnect();
        // Where no password is used, neither a new one nor a restart would help.
        const bool usesPassword = openVpn != nullptr || (openConnect != nullptr && !openConnect->password_authentication_disabled);
        if (!usesPassword) {
            m_asked.insert(key);
            return;
        }

        const QString name = Stats::VpnEndpointDisplayName(endpoint.tag);
        // OpenConnect is given its code with the configuration, so a new code takes a new start. OpenVPN asks for one each
        // time and has been given it: then it is the password that is wrong.
        const bool wantsNewCode = openConnect != nullptr && openConnect->otp_profile_id >= 0;
        if (wantsNewCode && m_recoveries.value(profileId).restarts < mostRestarts) {
            // Without the exit nothing works anyway. For any other one a restart would cut connections that do.
            if (endpoint.tag == exitTag) restartWithNewCode(name, profileId);
            else if (!m_offeredRestart) offerRestart(endpoint, name, profileId);
            return;
        }
        m_asked.insert(key);
        if (m_recoveries.value(profileId).questions >= mostQuestions) return;
        askForCredentials(endpoint, name, profileId, openVpn != nullptr ? openVpn->username : openConnect->username);
    }

    void VpnAuthController::restartWithNewCode(const QString &name, int profileId) {
        const qint64 now = nowSeconds();
        if (now - m_restartedAt < restartPauseSeconds) return;
        ++m_recoveries[profileId].restarts;
        m_restartedAt = now;
        m_offeredRestart = true;
        LogForUser(EngineText::tr("[VPN] %1 rejected the saved credentials; restarting the profile with a new one-time code.").arg(name));
        restart(m_control->runningSnapshot()->id, false);
    }

    void VpnAuthController::offerRestart(const VpnEndpointState &endpoint, const QString &name, int profileId) {
        m_offeredRestart = true;
        LogForUser(EngineText::tr("[VPN] %1 rejected its sign-in; it stays down until the profile restarts.").arg(name));
        const int runningId = m_control->runningSnapshot()->id;
        m_policy->offerVpnSignInRestart(name, endpoint.error, [self = QPointer(this), run = m_run, runningId, profileId](bool accepted) {
            if (!accepted || self == nullptr || self->m_run != run || !self->isRunning(runningId)) return;
            ++self->m_recoveries[profileId].restarts;
            self->restart(runningId, true);
        });
    }

    void VpnAuthController::askForCredentials(const VpnEndpointState &endpoint, const QString &name, int profileId, const QString &user) {
        ++m_recoveries[profileId].questions;
        LogForUser(EngineText::tr("[VPN] %1 rejected the saved credentials.").arg(name));

        VpnAuthChallenge question;
        question.endpointTag = endpoint.tag;
        question.kind = QStringLiteral("credentials");
        question.username = user;
        question.error = endpoint.error;
        question.message = endpoint.tag == exitTag
                               ? EngineText::tr("The server refused the credentials saved with this profile. Enter the ones "
                                                  "to use for this session; the profile itself is left unchanged.")
                               : EngineText::tr("The server refused the credentials saved with this profile. Enter the ones "
                                                  "to use for this session; the profile itself is left unchanged. Reconnecting "
                                                  "restarts the running profile and drops its open connections.");
        const int runningId = m_control->runningSnapshot()->id;
        m_policy->vpnCredentialsRejected(profileId, question, [self = QPointer(this), runningId, profileId](const QString &typedUser, const QString &password) {
            if (self == nullptr || !self->isRunning(runningId)) return;
            Session::SetTypedCredentials(profileId, {typedUser, password});
            self->restart(runningId, true);
        });
    }

    void VpnAuthController::restart(int runningId, bool interactive) {
        // Before the start, which can already be refused inside the call.
        m_restartingId = runningId;
        m_restartSerial = m_control->nextStartSerial();
        m_control->start({runningId, interactive, m_restartSerial});
    }
}
