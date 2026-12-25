// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/EnginePolicy.h"
#include "include/ui/fenosa/Question.h"

#include <QHash>
#include <QObject>
#include <QPointer>

namespace Fenosa {
    class SignIn;

    // What the engine asks and tells the user, as dialogs over the main window. None of them stops the program.
    class Questions final : public QObject, public Engine::EnginePolicy {
        Q_OBJECT

    public:
        using Exit = std::function<void(Engine::ExitReason reason, bool unattended)>;

        // exit ends the program; the window knows how.
        Questions(QWidget *window, Exit exit);

        void geoAssetMissingCategory(const QString &contextName, const QString &needed, const QString &whichFile) override;
        void confirmGeoAssetDownload(const QString &contextName, std::function<void(bool download)> answered) override;
        void geoAssetDownloadFinished(const QString &error) override;
        void killSwitchProblem() override;
        void killSwitchProblemResolved() override;
        void extraCoreNotPermitted() override;
        void startFailed(const Engine::StartRequest &request, Engine::StartOutcome outcome, const QString &title, const QString &error) override;
        void strictRouteUnavailable(const QString &error) override;
        void offerCoreReset(const QString &error, std::function<void(bool reset)> answered) override;
        void offerLeftoverTunAdapterRetry(const QString &error, std::function<void(bool retry)> answered) override;
        void stopFailed(const QString &error) override;
        Engine::SlowOperation slowOperation(Engine::SlowOperationKind kind, int delayMs) override;
        bool requestCorePrivileges(bool confirmed) override;
        void systemProxyNeedsMixedInbound() override;
        bool vpnPromptOpen() const override;
        void vpnChallenge(const VpnAuthChallenge &challenge) override;
        void vpnCredentialsRejected(int profileId, const VpnAuthChallenge &challenge,
                                    const std::function<void(const QString &username, const QString &password)> &retryWith) override;
        void offerVpnSignInRestart(const QString &endpointName, const QString &error, std::function<void(bool restart)> answered) override;
        void vpnChallengesCleared() override;
        void settingsNeedTunRestart() override;
        bool confirmRestartProgram() override;
        void testSessionBusy(const QString &text) override;
        void exitProgram(Engine::ExitReason reason, bool unattended) override;

    private:
        // A second question of a kind that is still open is answered with "no" at once.
        void ask(const QString &kind, const Question::Text &text, std::function<void(bool agreed)> answered);
        void tell(const QString &kind, const QString &title, const QString &body) const;
        void offerRestartAsAdministrator(const QString &why);
        void grantRights();
        void rightsGiven();
        void openSignIn(SignIn *dialog);

        QWidget *m_window;
        Exit m_exit;
        QHash<QString, QPointer<Question>> m_open;
        QPointer<Question> m_killSwitch;
        int m_killSwitchKind = 0;
        QPointer<SignIn> m_signIn;
#ifdef Q_OS_MACOS
        bool m_isAskingMacOS = false; // for the password
#endif
    };
} // namespace Fenosa
