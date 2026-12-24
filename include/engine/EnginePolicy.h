// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EngineTypes.h"
#include "include/engine/vpn/VpnAuth.h"

#include <QList>
#include <QString>

#include <functional>
#include <utility>

namespace Engine {
    enum class SlowOperationKind { Start, Stop };

    // A notice «this takes longer than usual» that may be on the screen. Copies mean the same notice.
    class SlowOperation {
    public:
        SlowOperation() = default;
        explicit SlowOperation(std::function<void()> takeAway) : m_takeAway(std::move(takeAway)) {}

        // Main thread. Harmless when there is no notice (any more).
        void dismiss() const {
            if (m_takeAway) m_takeAway();
        }

    private:
        std::function<void()> m_takeAway;
    };

    // What the engine cannot decide without the user, and what the user has to hear at once. With a window Fenosa::Questions asks;
    // without one Headless::Policy decides. Main thread.
    // Questions with an `answered` do not wait: it is called once, on the main thread, perhaps before the function returns. Those
    // that return a bool wait for the user, so the engine asks them only after something the user did. All others return at once.
    class EnginePolicy {
    public:
        virtual ~EnginePolicy() = default;

        // --- Starting and stopping ---

        // Interactive starts and stops only. The outcome has already gone out as startFinished.
        virtual void startFailed(const StartRequest &request, StartOutcome outcome, const QString &title, const QString &error) = 0;
        virtual void stopFailed(const QString &error) = 0;
        // The notice shows itself after delayMs, unless it was dismissed by then.
        virtual SlowOperation slowOperation(SlowOperationKind kind, int delayMs) = 0;

        // --- geoip.dat and geosite.dat, which some routing rules need ---

        virtual void geoAssetMissingCategory(const QString &contextName, const QString &needed, const QString &whichFile) = 0;
        // The files are missing. Load them now?
        virtual void confirmGeoAssetDownload(const QString &contextName, std::function<void(bool download)> answered) = 0;
        virtual void geoAssetDownloadFinished(const QString &error) = 0; // empty: all there

        // --- Tun and the system proxy ---

        // The core has no rights for Tun. True: now it has. confirmed: the user agreed before, so only the system still asks.
        virtual bool requestCorePrivileges(bool confirmed) = 0;
        // Tun did not start. Start the core afresh?
        virtual void offerCoreReset(const QString &error, std::function<void(bool reset)> answered) = 0;
        // Windows had not yet removed the Tun device of a session that ended badly. Try once more?
        virtual void offerLeftoverTunAdapterRetry(const QString &error, std::function<void(bool retry)> answered) = 0;
        virtual void strictRouteUnavailable(const QString &error) = 0;
        virtual void settingsNeedTunRestart() = 0;
        // The system proxy points to the mixed port, which is switched off.
        virtual void systemProxyNeedsMixedInbound() = 0;

        // --- The kill switch. Sys::KillSwitch knows the details ---

        virtual void killSwitchProblem() = 0; // it failed, or refused a start
        virtual void killSwitchProblemResolved() = 0;
        virtual void extraCoreNotPermitted() = 0; // the profile needs a second core, which it cannot let through

        // --- Signing in to a VPN (OpenVPN, OpenConnect, …) ---

        // As long as a question is on the screen, the engine asks no other and restarts nothing because of a refused sign-in.
        virtual bool vpnPromptOpen() const = 0;
        virtual void vpnChallenge(const VpnAuthChallenge &challenge) = 0;
        // retryWith starts the profile again with these, which are not saved.
        virtual void vpnCredentialsRejected(int profileId, const VpnAuthChallenge &challenge,
                                            const std::function<void(const QString &username, const QString &password)> &retryWith) = 0;
        // A VPN on the way, not the exit, refused. Only a new start makes it sign in with a fresh one-time code, and that cuts
        // all connections. Do it?
        virtual void offerVpnSignInRestart(const QString &endpointName, const QString &error,
                                           std::function<void(bool restart)> answered) = 0;
        // The profile is down: nobody waits for the answers any more.
        virtual void vpnChallengesCleared() = 0;

        // --- The program ---

        // A setting works only after a restart. Now?
        virtual bool confirmRestartProgram() = 0;
        // Interactive tests only: another one is running.
        virtual void testSessionBusy(const QString &text) = 0;
        // Ends the process in the way that fits. The engine asks for None and Restart. unattended: without a word to the user.
        virtual void exitProgram(ExitReason reason, bool unattended) = 0;
    };
}
