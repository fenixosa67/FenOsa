// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EnginePolicy.h"

namespace Headless {
    // Stands where the window would be. There is nobody to ask: what a dialog would have said goes to the log, and every question
    // gets the answer that is safe without a user. Never waits.
    class Policy final : public Engine::EnginePolicy {
    public:
        using Answer = std::function<void(bool)>;

        // ---- Starting and stopping a profile ----
        void startFailed(const Engine::StartRequest &request, Engine::StartOutcome outcome, const QString &title, const QString &error) override;
        void stopFailed(const QString &error) override;
        void extraCoreNotPermitted() override;
        void strictRouteUnavailable(const QString &error) override;
        void offerCoreReset(const QString &error, Answer answered) override;
        void offerLeftoverTunAdapterRetry(const QString &error, Answer answered) override;
        Engine::SlowOperation slowOperation(Engine::SlowOperationKind kind, int delayMs) override;
        bool requestCorePrivileges(bool confirmed) override;
        void systemProxyNeedsMixedInbound() override;
        void testSessionBusy(const QString &text) override;

        // ---- Files of the Xray core ----
        void geoAssetMissingCategory(const QString &contextName, const QString &needed, const QString &whichFile) override;
        void confirmGeoAssetDownload(const QString &contextName, Answer answered) override;
        void geoAssetDownloadFinished(const QString &error) override;

        // ---- Kill switch ----
        void killSwitchProblem() override;
        void killSwitchProblemResolved() override {}

        // ---- Signing in to a VPN ----
        bool vpnPromptOpen() const override { return false; }
        void vpnChallenge(const VpnAuthChallenge &challenge) override;
        void vpnCredentialsRejected(int profileId, const VpnAuthChallenge &challenge,
                                    const std::function<void(const QString &username, const QString &password)> &retryWith) override;
        void offerVpnSignInRestart(const QString &endpointName, const QString &error, Answer answered) override;
        void vpnChallengesCleared() override {}

        // ---- Restarts ----
        void settingsNeedTunRestart() override;
        bool confirmRestartProgram() override;
        void exitProgram(Engine::ExitReason reason, bool unattended) override;
    };
} // namespace Headless
