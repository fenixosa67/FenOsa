// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/FrontEnd.h"
#include "include/engine/vpn/VpnAuth.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include <functional>

namespace Engine {
    class EngineControl;
    struct VpnReport;

    // Signs the OpenVPN and OpenConnect endpoints of the running profile in: watches them, answers what can be answered with
    // a one-time code, and asks the front end for the rest. Lives on the main thread.
    class VpnAuthController final : public QObject {
        Q_OBJECT

    public:
        // Both outlive it.
        VpnAuthController(const PolicyRef &policy, EngineControl *control, QObject *parent = nullptr);

        void noteRunStarted();
        // Before another start or stop. switching: another start is the reason.
        void noteRunStopped(int profileId, bool manual, bool switching);

        // Do not wait. The core's error, or an empty one, goes to done on the main thread.
        void answer(const QString &endpointTag, const QString &challengeId, const VpnAuthAnswer &reply,
                    const std::function<void(const QString &error)> &done = {});
        void cancel(const QString &endpointTag, const QString &challengeId);
        // Cancels it after so many seconds, or at its own deadline if that comes first; not if it is gone by then.
        void cancelAtDeadline(const VpnAuthChallenge &challenge, int capSec);

        // As of the last look at the endpoints.
        QList<VpnAuthChallenge> pendingChallenges() const { return m_pending; } // that are left to a person
        bool authFailed() const { return m_authFailed; }                       // of any of them
        // The state of the endpoint by which the traffic leaves; empty when that is no VPN.
        QString exitStateText() const { return m_shown.exitState; }

    signals:
        void endpointStatusChanged(const QString &summary, const QString &detail, bool problem);
        // Follows it, except at the beginning and the end of a run.
        void exitStateChanged();

    private:
        // What is known of an endpoint in this run.
        struct Endpoint {
            bool isBeingAnswered = false;
            QString lastCode;
            int rejectedCodes = 0;
            qint64 rejectedAt = 0;
        };
        // What was done about the refused sign-ins of a profile. Outlives the restarts that belong to it, or they would never
        // end.
        struct Recovery {
            int restarts = 0;
            int questions = 0;
        };
        struct Shown {
            QString summary;
            QString detail;
            QString exitState;
            bool operator==(const Shown &) const = default;
        };

        void look();
        void onReport(quint64 run, const VpnReport &report);
        void beginRun();

        void showStates(const QList<VpnEndpointState> &states);
        void noteConnected(const QString &tag);

        // Whether nobody has to be asked, now or at all.
        bool answersItself(const VpnAuthChallenge &challenge);
        void ask(const VpnAuthChallenge &challenge);

        void onRefusedSignIn(const VpnEndpointState &endpoint);
        void restartWithNewCode(const QString &name, int profileId);
        void offerRestart(const VpnEndpointState &endpoint, const QString &name, int profileId);
        void askForCredentials(const VpnEndpointState &endpoint, const QString &name, int profileId, const QString &user);
        void restart(int runningId, bool interactive);
        bool isRunning(int profileId) const;

        PolicyRef m_policy;
        EngineControl *m_control;

        QTimer m_lookTimer;
        bool m_isLooking = false;

        // Of this run.
        quint64 m_run = 0;
        QHash<QString, Endpoint> m_endpoints;     // by tag
        QHash<QString, QString> m_lastStates;     // by tag
        QSet<QString> m_asked;                    // by challengeKey()
        QHash<QString, QTimer *> m_cancelTimers;  // by challengeKey()
        QList<VpnAuthChallenge> m_pending;
        Shown m_shown;
        bool m_authFailed = false;
        bool m_offeredRestart = false; // or did it: one question in a run

        // Of the runs until the user stops the profile.
        QHash<int, Recovery> m_recoveries; // by profile
        qint64 m_restartedAt = 0;
        // The profile that is being restarted for a sign-in, until it is stopped for that, and the number of that start.
        int m_restartingId = -1;
        quint64 m_restartSerial = 0;
    };
}
