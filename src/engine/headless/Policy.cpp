// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/Policy.h"

#include "include/base/UserLog.h"
#include "include/engine/EngineHost.h"
#include "include/engine/app/ExitCodes.h"
#include "include/engine/headless/Runtime.h"
#include "include/engine/vpn/VpnAuthController.h"
#include "include/engine/vpn/VpnEndpoints.h"
#include "include/sys/KillSwitch.hpp"

#include <QCoreApplication>
#include <QPointer>
#include <QTimer>

namespace Headless {
    namespace {
        // A sign-in is given up at its deadline, or after this if it has none.
        constexpr int longestSignInSeconds = 300;

        // What the owner of this computer can do about a kill switch that does not start. Empty when nothing is known.
        QString killSwitchAdvice(const Sys::KillSwitch &killSwitch) {
#ifdef Q_OS_LINUX
            // The guard says "unsupported" when it was given single capabilities instead of root.
            if (killSwitch.failureCode() == QLatin1String("unsupported") && !killSwitch.identityUnsupported()) {
                return QStringLiteral("a unit that grants capabilities instead of root cannot use it");
            }
#endif
            if (!killSwitch.failedForPrivileges()) return {};
#ifdef Q_OS_WIN
            return QStringLiteral("run FenOsa as a service or elevated");
#else
            return QStringLiteral("it needs root (euid 0)");
#endif
        }

        QString tunRightsAdvice() {
#if defined(Q_OS_WIN)
            return QStringLiteral("run FenOsa as a service or from an elevated prompt");
#elif defined(Q_OS_MACOS)
            return QStringLiteral("run FenOsa as a LaunchDaemon (root) or install a setuid core");
#else
            return QStringLiteral("run the unit as root, grant it CAP_NET_ADMIN, or install a setuid core");
#endif
        }
    } // namespace

    // ---- Starting and stopping a profile ----

    void Policy::startFailed(const Engine::StartRequest &request, Engine::StartOutcome, const QString &title, const QString &error) {
        LogForUser(QStringLiteral("Profile %1 failed to start: %2: %3").arg(QString::number(request.profileId), title, error));
    }

    void Policy::stopFailed(const QString &error) {
        LogForUser(QStringLiteral("Stop return error: ") + error);
    }

    void Policy::extraCoreNotPermitted() {
        LogForUser(QStringLiteral("[Kill switch] The profile was not started: its extra core could not be allowed through the kill switch."));
    }

    void Policy::strictRouteUnavailable(const QString &error) {
        LogForUser(QStringLiteral("Windows could not enable strict routing; disable Strict route in the Tun Settings. Error: ") + error);
    }

    void Policy::offerCoreReset(const QString &error, Answer answered) {
        LogForUser(QStringLiteral("Tun did not come up, the core is left running: ") + error);
        answered(false);
    }

    void Policy::offerLeftoverTunAdapterRetry(const QString &error, Answer answered) {
        LogForUser(QStringLiteral("Windows still held the Tun adapter of an earlier session; start the profile again: ") + error);
        answered(false);
    }

    Engine::SlowOperation Policy::slowOperation(Engine::SlowOperationKind kind, int delayMs) {
        const auto name = kind == Engine::SlowOperationKind::Start ? QStringLiteral("start") : QStringLiteral("stop");
        const QPointer<QTimer> notice(new QTimer(QCoreApplication::instance()));
        notice->setSingleShot(true);
        notice->callOnTimeout([name, delayMs] {
            LogForUser(QStringLiteral("The profile %1 has not finished after %2 ms.").arg(name).arg(delayMs));
        });
        notice->start(delayMs);
        return Engine::SlowOperation([notice] {
            // Gone already when the program is ending.
            if (notice.isNull()) return;
            notice->stop();
            notice->deleteLater();
        });
    }

    bool Policy::requestCorePrivileges(bool) {
        LogForUser(QStringLiteral("The core lacks the privileges Tun needs: %1.").arg(tunRightsAdvice()));
        return false;
    }

    void Policy::systemProxyNeedsMixedInbound() {
        LogForUser(QStringLiteral("Cannot set system proxy when mixed inbound is disabled."));
    }

    void Policy::testSessionBusy(const QString &text) {
        LogForUser(text);
    }

    // ---- Files of the Xray core ----

    void Policy::geoAssetMissingCategory(const QString &contextName, const QString &needed, const QString &whichFile) {
        LogForUser(QStringLiteral("[Geo assets] The Xray config \"%1\" needs \"%2\", which the installed %3 does not contain; "
                                   "point the GeoIP/GeoSite asset URL at a source that provides it.")
                        .arg(contextName, needed, whichFile));
    }

    void Policy::confirmGeoAssetDownload(const QString &contextName, Answer answered) {
        LogForUser(QStringLiteral("[Geo assets] Downloading geoip.dat / geosite.dat for the Xray config \"%1\".").arg(contextName));
        answered(true);
    }

    void Policy::geoAssetDownloadFinished(const QString &error) {
        LogForUser(error.isEmpty() ? QStringLiteral("[Geo assets] Installed; a start that failed for them is retried once.")
                                    : QStringLiteral("[Geo assets] Download failed: ") + error.trimmed());
    }

    // ---- Kill switch ----

    void Policy::killSwitchProblem() {
        const auto &killSwitch = *Sys::KillSwitch::instance();
        if (killSwitch.state() != Sys::KillSwitch::State::Failed) return;
        // That one is active and blocks, and it has already said that no profile can start.
        if (killSwitch.failedForIdentity()) return;
        auto line = QStringLiteral("[Kill switch] Not active (%1): %2").arg(killSwitch.failureCode(), killSwitch.failureText().simplified());
        if (const auto advice = killSwitchAdvice(killSwitch); !advice.isEmpty()) line += QStringLiteral(" Hint: %1.").arg(advice);
        LogForUser(line);
    }

    // ---- Signing in to a VPN ----

    void Policy::vpnChallenge(const VpnAuthChallenge &challenge) {
        LogForUser(QStringLiteral("[VPN] %1 asks for a %2 sign-in that nothing here can answer; it is cancelled at its deadline "
                                   "(at most %3 s).")
                        .arg(Stats::VpnEndpointDisplayName(challenge.endpointTag), challenge.kind, QString::number(longestSignInSeconds)));
        if (const auto *engine = Engine::host()) engine->vpnAuth()->cancelAtDeadline(challenge, longestSignInSeconds);
    }

    void Policy::vpnCredentialsRejected(int profileId, const VpnAuthChallenge &challenge,
                                        const std::function<void(const QString &, const QString &)> &) {
        LogForUser(QStringLiteral("[VPN] %1 (profile %2) rejected the saved credentials; update them in the profile (status: vpn_auth_failed).")
                        .arg(Stats::VpnEndpointDisplayName(challenge.endpointTag), QString::number(profileId)));
    }

    void Policy::offerVpnSignInRestart(const QString &endpointName, const QString &, Answer answered) {
        LogForUser(QStringLiteral("[VPN] %1: restart the profile to sign it in again (status: vpn_auth_failed).").arg(endpointName));
        answered(false);
    }

    // ---- Restarts ----

    void Policy::settingsNeedTunRestart() {
        LogForUser(QStringLiteral("Tun Settings changed; they take effect when Tun restarts."));
    }

    bool Policy::confirmRestartProgram() {
        LogForUser(QStringLiteral("A changed setting needs a program restart; it takes effect after the next restart."));
        return false;
    }

    void Policy::exitProgram(Engine::ExitReason reason, bool) {
        // Tun and administrator rights belong to whoever starts this process, so it cannot come back with more of them.
        switch (reason) {
            case Engine::ExitReason::None:
                return Runtime::requestExit(Engine::ExitCode::Ok, QStringLiteral("shutdown requested"));
            case Engine::ExitReason::Restart:
                return Runtime::requestExit(Engine::ExitCode::Restart, QStringLiteral("restart requested"));
            case Engine::ExitReason::RestartWithTun:
                return LogForUser(QStringLiteral("Restarting with Tun is not available in headless mode; ignored."));
            case Engine::ExitReason::RestartElevated:
                return LogForUser(QStringLiteral("Restarting elevated is not available in headless mode; ignored."));
        }
    }
} // namespace Headless
