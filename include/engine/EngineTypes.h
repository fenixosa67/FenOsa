// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QFlags>
#include <QtGlobal>

// The words in which the engine, the window and the API talk about a connection.
namespace Engine {
    enum class ConnectionState { Idle, Connecting, Running, Stopping };

    struct StartRequest {
        int profileId = -1;
        // A person waits for the answer and may be asked things. Otherwise trouble goes to startFinished and the log only.
        bool interactive = true;
        quint64 serial = 0; // from nextStartSerial(); 0: nobody waits for the end of this very start
    };

    // How a start ended. All but the first: the profile does not run.
    enum class StartOutcome {
        Started,
        Exiting,                // the program is on its way out
        NotFound,               // no such profile
        GroupUnavailable,       // its subscription is gone or put away
        KillSwitchInactive,     // the kill switch is wanted but does not hold
        Superseded,             // a newer start or a stop came
        CoreUnavailable,        // the core does not run
        BuildFailed,            // no configuration came out of the settings
        Busy,                   // the previous start or stop did not end in time
        ExtraCoreBlocked,       // the kill switch cannot let the second core through
        GeoAssetsMissing,       // the routing needs geoip.dat or geosite.dat
        StrictRouteUnavailable, // Windows did not allow the strict route
        TunFailed,              // the Tun device did not come up
        StartFailed,            // the core said no
    };

    struct StopOptions {
        bool crash = false;       // the core is gone already
        bool block = false;       // return only when the profile is down
        bool manual = false;      // the user wants no connection, so starts that wait are dropped
        bool interactive = true;  // as in StartRequest
        int rpcTimeoutMs = 0;     // how long the core may take; 0: as long as any request
        bool skipTests = false;   // leave a running test alone
        bool keepIntent = false;  // makes room for the next start: starts that wait stay valid
    };

    // For a change of Tun, the system proxy or the routing.
    struct ModeChange {
        bool save = true;         // remember it for the next session
        bool interactive = true;  // as in StartRequest, also for the start that follows from the change
        bool restart = true;      // bring a running profile up again if it needs that
        quint64 restartSerial = 0;
    };

    // What the running profile does not know of yet. The window finds the words.
    enum class RestartReason { Settings, Routing, Profile, Group };

    enum class ExitReason {
        None,            // simply end
        Restart,         // and start again
        RestartWithTun,  // with administrator rights, then switch Tun on
        RestartElevated, // with administrator rights
    };

    enum class TestKind { Latency, Ip, Speed };

    // In bytes per second.
    struct LiveRates {
        qint64 proxyUp = 0, proxyDown = 0;
        qint64 directUp = 0, directDown = 0;
    };

    // What GET /v1/events of the API tells apart; it names them in this order.
    enum class ChangeTopic { Status = 1 << 0, Groups = 1 << 1, Profiles = 1 << 2, Tests = 1 << 3, Settings = 1 << 4 };
    Q_DECLARE_FLAGS(ChangeTopics, ChangeTopic)
    Q_DECLARE_OPERATORS_FOR_FLAGS(ChangeTopics)
}
