// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/supervisor/CoreSupervisor.h"

#include "include/api/RPC.h"
#include "include/base/App.h"
#include "include/base/Dialogs.h"
#include "include/base/Log.h"
#include "include/base/Notice.h"
#include "include/base/Threads.h"
#include "include/base/UserLog.h"
#include "include/database/DatabaseManager.h"
#include "include/engine/EngineEvents.h"
#include "include/engine/Lifecycle.h"
#include "include/engine/ThreadCheck.h"
#include "include/engine/supervisor/CoreOutput.h"
#include "include/engine/supervisor/CorePeer.h"
#include "include/engine/supervisor/CoreProcess.h"
#include "include/session/Core.h"
#include "include/sys/CoreElevation.hpp"
#include "include/sys/KillSwitch.hpp"
#include "include/sys/ChildGroup.h"

#include <QCoreApplication>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMutexLocker>
#include <QPointer>
#include <QUuid>

#include <memory>
#include <utility>

namespace Engine {
    namespace {
        using Configs::Settings;

        constexpr int connectWithinMs = 20000;
        // After a kill, so its ports and the Tun adapter are free again.
        constexpr int respawnAfterKillMs = 200;
        constexpr int rightsWithinMs = 5000;
        constexpr int rightsRetries = 2;
        constexpr int rightsRetryAfterMs = 10000;

        void logRestart() {
            LogForUser("[Warn] " + QObject::tr("Restarting the core ..."));
        }

        QString notInTime() {
            return QStringLiteral("did not connect within %1 s").arg(connectWithinMs / 1000);
        }

        void refuse(QLocalSocket *socket) {
            socket->close();
            socket->deleteLater();
        }
    }

    CoreSupervisor::CoreSupervisor(QObject *parent) : QObject(parent) {
        connect(EngineEvents::instance(), &EngineEvents::extraCoreExited, this,
                [] { Lifecycle::StopRunningProfile(false, false, false, true); });
        for (auto *timer : {&m_respawnTimer, &m_connectTimer}) timer->setSingleShot(true);
        connect(&m_respawnTimer, &QTimer::timeout, this, [this] {
            // One that was asked for since then has taken its place.
            if (m_state != CoreState::Backoff || isEnding()) return;
            setState(CoreState::Starting);
            respawnNow();
        });
        connect(&m_connectTimer, &QTimer::timeout, this, &CoreSupervisor::onConnectTimeout);
    }

    CoreSupervisor::~CoreSupervisor() {
        const QMutexLocker lock(&m_processMutex);
        if (m_process != nullptr) disconnect(m_process, nullptr, m_process, nullptr);
    }

    CoreSupervisor::Launch *CoreSupervisor::launchOf(quint64 number) {
        ENGINE_CHECK_MAIN_THREAD();
        if (number > m_launch.number) m_launch = {.number = number};
        return number == m_launch.number && !m_launch.isOver ? &m_launch : nullptr;
    }

    quint64 CoreSupervisor::currentLaunch() const {
        const QMutexLocker lock(&m_processMutex);
        return m_process != nullptr ? m_process->number() : 0;
    }

    bool CoreSupervisor::isEnding() const {
        return m_state == CoreState::ShuttingDown || Settings().prepare_exit;
    }

    bool CoreSupervisor::canStartCore() const {
        const CoreState state = m_state;
        return state != CoreState::ListenFailed && state != CoreState::ShuttingDown;
    }

    void CoreSupervisor::setState(CoreState state) {
        if (m_state.exchange(state) != state) emit stateChanged(state);
    }

    // ---- The first start and the end

    bool CoreSupervisor::listen() {
        m_program = Core::ProgramPath();
        m_debug = Settings().log_level == QLatin1String("debug");
        const QString name = "fenosaIPC-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
        Settings().core_socket_name = name;
        m_server = new QLocalServer(this);
        m_server->setSocketOptions(QLocalServer::UserAccessOption);
        connect(m_server, &QLocalServer::newConnection, this, &CoreSupervisor::onNewConnection);
        if (m_server->listen(name)) return true;

        const QString error = m_server->errorString();
        LOG_WARN("Failed to start IPC server: " + error);
        m_lastFailure = tr("FenOsa could not open the local channel the core connects to (%1), so no profile can start.").arg(error);
        setState(CoreState::ListenFailed);
        emit listenFailed(error);
        PostNotice({NoticeLevel::Error, tr("Core unavailable"), m_lastFailure});
        return false;
    }

    void CoreSupervisor::start(int profileId) {
        if (m_state != CoreState::NotStarted || m_server == nullptr) return;
        if (profileId >= 0) m_startWhenUp = profileId;
        setState(CoreState::Starting);
        runOnThread([this, program = m_program, channel = m_server->fullServerName(), debug = m_debug] {
            // Held until it is started: a core that connects at once waits for it in onNewConnection().
            const QMutexLocker lock(&m_processMutex);
            m_process = new CoreProcess(program, channel, debug);
            follow(m_process);
            m_process->launch();
        }, DS_cores);
    }

    void CoreSupervisor::stopRestarting() {
        setState(CoreState::ShuttingDown);
        m_asksForRights = false;
        m_respawnTimer.stop();
        m_connectTimer.stop();
    }

    void CoreSupervisor::shutdown(int killWaitMs) {
        // First of all: no timer may start another core while the events are handled below.
        stopRestarting();
        runOnThread([this, killWaitMs] {
            if (m_process != nullptr) m_process->end(killWaitMs);
        }, DS_cores, true);
        if (m_server != nullptr) m_server->close();
    }

    void CoreSupervisor::killForExit() {
        ENGINE_CHECK_MAIN_THREAD();
        stopRestarting();
        runOnThread([this] {
            if (m_process == nullptr) return;
            Sys::ChildGroup::Kill(m_process);
            m_process->kill();
        }, DS_cores);
    }

    // ---- Restarts that were asked for

    void CoreSupervisor::forgetFailures() {
        m_asksForRights = false;
        m_respawnTimer.stop();
        m_connectTimer.stop();
        m_policy.startOver();
        m_lastFailure.clear();
        m_lastCoreError.clear();
        setState(CoreState::Starting);
    }

    // CoreProcess says nothing about the exit of the core that it replaces.
    void CoreSupervisor::respawnNow(const std::function<void()> &before) {
        if (auto *replaced = launchOf(currentLaunch())) replaced->isOver = true;
        ++m_restarts;
        runOnThread([this, before] {
            if (m_process == nullptr || Settings().prepare_exit) return;
            if (before) before();
            m_process->relaunch();
        }, DS_cores);
    }

    // The exit is reported like any other, and onExit() starts the next core. Any thread.
    void CoreSupervisor::killAndRespawn(const std::function<void()> &before, bool wait) {
        runOnThread([this, before] {
            if (m_process == nullptr) return;
            if (before) before();
            m_killedLaunch = m_process->number();
            m_process->end();
        }, DS_cores, wait);
    }

    void CoreSupervisor::respawnIn(int delayMs) {
        setState(CoreState::Backoff);
        m_respawnTimer.start(delayMs);
    }

    bool CoreSupervisor::resetCore() {
        if (m_state == CoreState::ListenFailed) LogForUser("[ERROR] " + m_lastFailure);
        if (!canStartCore() || isEnding()) return false;
        const auto stopProfile = [] { Lifecycle::StopRunningProfile(true, true, true); };
        const CoreState was = m_state;
        forgetFailures();
        if (was == CoreState::Backoff || was == CoreState::GaveUp) { // there is none to kill
            m_startWhenUp = Configs::NoProfileId;
            Lifecycle::ClearResumeTarget();
            logRestart();
            respawnNow(stopProfile);
            return true;
        }
        killAndRespawn([stopProfile] {
            stopProfile();
            // With nothing running the stop leaves the profile of an earlier crash.
            Lifecycle::ClearResumeTarget();
        }, false);
        return true;
    }

    bool CoreSupervisor::restartNotListening(int profileId) {
        if (!canStartCore() || isEnding()) return false;
        forgetFailures();
        m_startWhenUp = profileId;
        respawnNow();
        return true;
    }

    void CoreSupervisor::restartForGuard() {
        if (!canStartCore() || isEnding()) return;
        forgetFailures();
        respawnNow([] { Lifecycle::StopRunningProfile(true, true, false); });
    }

    void CoreSupervisor::killForPrivilegeChange() {
        const CoreState state = m_state;
        if (state == CoreState::ListenFailed || state == CoreState::ShuttingDown) return;
        if (state != CoreState::Backoff && state != CoreState::GaveUp) return killAndRespawn({}, true);
        // There is none to kill, only a wait to cut short.
        QMetaObject::invokeMethod(this, [this] {
            const bool stillDown = m_state == CoreState::Backoff || m_state == CoreState::GaveUp;
            if (!stillDown || isEnding()) return;
            forgetFailures();
            m_startWhenUp = Lifecycle::ResumeTargetId();
            logRestart();
            respawnNow();
        }, Qt::QueuedConnection);
    }

    // ---- What starts with the core

    bool CoreSupervisor::setStartWhenUp(int profileId) {
        const QMutexLocker lock(&m_processMutex);
        if (m_process == nullptr) return false;
        m_startWhenUp = profileId;
        return true;
    }

    bool CoreSupervisor::deferToStartingCore(int profileId) {
        ENGINE_CHECK_MAIN_THREAD();
        if (m_state != CoreState::Starting || isEnding()) return false;
        m_startWhenUp = profileId;
        return true;
    }

    void CoreSupervisor::cancelResume() {
        ENGINE_CHECK_MAIN_THREAD();
        m_startWhenUp = Configs::NoProfileId;
        Lifecycle::ClearResumeTarget();
        emit resumeCancelled();
    }

    qint64 CoreSupervisor::corePid() const {
        const QMutexLocker lock(&m_processMutex);
        return m_process != nullptr ? m_process->corePid() : 0;
    }

    bool CoreSupervisor::runningWithoutGuardIdentity() const {
#ifdef Q_OS_WIN
        return false;
#else
        // Where it cannot get that identity, a restart would not change anything.
        if (!Settings().core_running || Sys::KillSwitch::instance()->identityUnsupported()) return false;
        const QMutexLocker lock(&m_processMutex);
        return m_process != nullptr && !m_process->isInGuardGroup();
#endif
    }

    // ---- The process, on DS_cores

    void CoreSupervisor::follow(CoreProcess *process) {
        const auto output = std::make_shared<CoreOutput>();
        // The process as the receiver keeps all of this on its thread.
        connect(process, &QProcess::readyReadStandardOutput, process,
                [process, output] { output->standardOutput(process->readAllStandardOutput()); });
        connect(process, &QProcess::readyReadStandardError, process,
                [process, output] { output->standardError(process->number(), process->readAllStandardError()); });
        connect(process, &QProcess::started, process, [this, process] {
            QMetaObject::invokeMethod(this, [this, number = process->number()] { onSpawned(number); }, Qt::QueuedConnection);
        });
        connect(process, &QProcess::errorOccurred, process, [this, process](QProcess::ProcessError error) {
            const QString text = process->errorString();
            const bool neverRan = error == QProcess::FailedToStart;
            if (neverRan) {
                process->noteFailedStart();
                LogForUser("start core error occurred: " + text + "\n");
            }
            LOG_ERROR(QStringLiteral("core process error %1: %2").arg(static_cast<int>(error)).arg(text));
            // For a restart on Windows this is the only report of it.
            if (neverRan) tellExit(process->number(), {.neverRan = true, .lastWords = LastWords::Shortened(text)});
        });
        connect(process, &QProcess::finished, process, [](int code, QProcess::ExitStatus status) {
            const bool crashed = status == QProcess::CrashExit;
            const auto line = QStringLiteral("core process exited: code=%1 status=%2%3")
                                  .arg(QString::number(code), crashed ? QStringLiteral("crash") : QStringLiteral("normal"),
                                       Settings().prepare_exit ? QStringLiteral(" (during shutdown)") : QString());
            if (crashed || code != 0) LOG_ERROR(line);
            else LOG_INFO(line);
        });
        connect(process, &QProcess::stateChanged, process, [this, process, output, ran = false](QProcess::ProcessState state) mutable {
            if (state == QProcess::Running) ran = true;
            if (state != QProcess::NotRunning) return;
            onProcessGone(process, std::exchange(ran, false), [output](quint64 number) { return output->lastWords(number); });
        });
    }

    void CoreSupervisor::onProcessGone(CoreProcess *process, bool wasRunning,
                                       const std::function<QString(quint64)> &lastWords) {
        // All of it before the stop below: a restart may come in while that one waits.
        const quint64 number = process->number();
        const bool neverRan = process->hasNotStarted();
        const bool hasCode = !neverRan && process->exitStatus() == QProcess::NormalExit;
        const Exit exit{
            .neverRan = neverRan,
            .code = hasCode ? process->exitCode() : -1,
            .lastWords = neverRan ? LastWords::Shortened(process->errorString()) : lastWords(number),
        };
        Settings().core_running = false;
        if (Settings().prepare_exit || process->isRelaunching()) return;
        if (!neverRan) {
            LogForUser("[Fatal] " + QObject::tr("Core exited, cleaning up..."));
            Lifecycle::StopRunningProfile(true, true, false);
#ifdef Q_OS_MACOS
            RestoreSystemDns(process->program());
#endif
        }
        // On Unix a program that cannot be run gets here first, without a reason; errorOccurred() comes with it.
        if (neverRan || wasRunning) tellExit(number, exit);
    }

    void CoreSupervisor::tellExit(quint64 number, const Exit &exit) {
        QMetaObject::invokeMethod(this, [this, number, exit] { onExit(number, exit); }, Qt::QueuedConnection);
    }

    // ---- It connects

    void CoreSupervisor::onSpawned(quint64 number) {
        const auto *launch = launchOf(number);
        // It may have connected before this news of it came.
        if (launch == nullptr || launch->hasConnected || m_state != CoreState::Starting || isEnding()) return;
        m_connectTimer.start(connectWithinMs);
    }

    void CoreSupervisor::onConnectTimeout() {
        if (m_state != CoreState::Starting || isEnding()) return;
        auto *launch = launchOf(currentLaunch());
        if (launch == nullptr || launch->hasConnected) return;
        launch->isTooLate = true;
        LogForUser("[Warn] " + tr("The core did not connect within %1 s, restarting it.").arg(connectWithinMs / 1000));
        // Not as one that is killed on purpose: this is a failure.
        runOnThread([this, number = launch->number] {
            if (m_process != nullptr && m_process->number() == number) m_process->end();
        }, DS_cores);
    }

    void CoreSupervisor::onNewConnection() {
        ENGINE_CHECK_MAIN_THREAD();
        auto *socket = m_server->nextPendingConnection();
        if (socket == nullptr) return;
        quint64 number = 0;
        bool isCore = false;
        {
            const QMutexLocker lock(&m_processMutex);
            if (m_process != nullptr) {
                // In this order: a restart in between makes the process a different one.
                number = m_process->number();
                isCore = IsConnectedTo(*socket, m_process->processId());
            }
        }
        if (!isCore) {
            LogForUser("[Warn] IPC connection from unexpected process rejected");
            return refuse(socket);
        }
        auto *launch = launchOf(number);
        if (launch == nullptr || launch->isTooLate) return refuse(socket); // the next one is on its way

        API::defaultClient->Reconnect(socket);
        emit rpcConnected();
        Settings().core_running = true;
        if (isEnding()) return; // nothing is started or restored any more
        if (!std::exchange(launch->hasConnected, true)) launch->connected.start();
        m_connectTimer.stop();
        setState(CoreState::Connected);
        m_asksForRights = true;
        askForRights(number, 0);
    }

    void CoreSupervisor::askForRights(quint64 number, int retry) {
        runOnNewThread([self = QPointer(this), number, retry] {
            bool answered = false;
            const auto rights = API::defaultClient->Privileges(&answered, rightsWithinMs);
            // By way of the application: whether this object is still there can only be told on the main thread.
            QMetaObject::invokeMethod(QCoreApplication::instance(), [=] {
                if (self) self->onRights(number, retry, answered, rights);
            }, Qt::QueuedConnection);
        });
    }

    void CoreSupervisor::onRights(quint64 number, int retry, bool answered, const API::PrivilegeInfo &rights) {
        const auto isServing = [this, number] {
            return number == m_launch.number && m_launch.hasConnected && m_state == CoreState::Connected && !isEnding();
        };
        if (!isServing() || (retry == 0 && !m_asksForRights)) return;
        // Then it is going down, and its exit decides about the profile that waits.
        if (!answered && !API::defaultClient->IsConnected()) return;

        if (answered) noteRights(number, rights); // else what an earlier core said is still the best guess
        QString line = QStringLiteral("elevated: ") + (answered && rights.privileged ? "yes" : "no");
        if (answered && !rights.detail.isEmpty()) line += QStringLiteral(" (%1)").arg(rights.detail);
        if (retry > 0) line += QStringLiteral(" (retry %1)").arg(retry);
        LOG_INFO(line);
        if (!answered && retry < rightsRetries) {
            QTimer::singleShot(rightsRetryAfterMs, this, [this, isServing, number, retry] {
                if (isServing()) askForRights(number, retry + 1);
            });
        }
        if (retry > 0) return;

        m_asksForRights = false; // before the signal: a start from there would wait for another one
        m_policy.noteServing();
        emit coreStarted(std::exchange(m_startWhenUp, Configs::NoProfileId));
    }

    void CoreSupervisor::noteRights(quint64 number, const API::PrivilegeInfo &rights) {
        Core::SetRights(rights);
        const QMutexLocker lock(&m_processMutex);
        const bool throughGrant = m_process->number() == number && m_process->isElevated();
        Sys::CoreElevation::NoteCoreReport(throughGrant, rights.privileged);
        if (rights.corePid > 0 && m_process->noteElevatedPid(rights.corePid, number)) {
            LOG_INFO(QStringLiteral("elevated core: PID %1 (stub PID %2)").arg(rights.corePid).arg(m_process->processId()));
        }
    }

    // ---- It goes down

    void CoreSupervisor::onExit(quint64 number, const Exit &exit) {
        auto *launch = launchOf(number);
        if (launch == nullptr) return; // the same exit can be reported twice
        launch->isOver = true;
        // Until coreStarted it was given nothing to do: it counts as one that never connected.
        const bool wasAsked = launch->hasConnected && std::exchange(m_asksForRights, false);
        const bool served = launch->hasConnected && !wasAsked && !exit.neverRan;
        const bool onPurpose = m_killedLaunch == number;
        if (!onPurpose) noteCause(*launch, exit);
        if (isEnding()) return;
        m_connectTimer.stop();

        if (onPurpose) {
            m_policy.startOver();
            // A start that waited for this core waits for the next one.
            if (!wasAsked || m_startWhenUp < 0) m_startWhenUp = Lifecycle::ResumeTargetId();
            logRestart();
            return respawnIn(respawnAfterKillMs);
        }
        if (dropsGuardIdentity(exit, served)) return;

        m_policy.noteExit(served ? std::optional(launch->connected.elapsed()) : std::nullopt, MonotonicMs());
        // A core that never served has not taken over the profile that waits for it.
        if (served || m_startWhenUp < 0) chooseNextProfile();
        emit coreExited(served);
        if (m_policy.givesUp(m_startWhenUp >= 0)) return giveUp(m_lastCoreError);
        logRestart();
        respawnIn(m_policy.delayMs());
    }

    void CoreSupervisor::noteCause(const Launch &launch, const Exit &exit) {
        // What it said before it was killed for being late is not the reason, unless it was in a panic already.
        const bool isLate = launch.isTooLate && !LastWords::IsPanic(exit.lastWords);
        m_lastCoreError = isLate ? notInTime() : exit.lastWords;
    }

    // The core refuses to run without the identity that the kill switch lets through. That is no failure of the core: the
    // kill switch fails instead, and the next core is not asked to have it.
    bool CoreSupervisor::dropsGuardIdentity(const Exit &exit, bool served) {
        auto *killSwitch = Sys::KillSwitch::instance();
        if (served || exit.code != Sys::KillSwitch::kCoreIdentityExitCode || killSwitch->identityUnsupported()) {
            return false;
        }
        const QString why = m_lastCoreError.isEmpty() ? QStringLiteral("kill switch: cannot adopt the guard group") : m_lastCoreError;
        killSwitch->noteIdentityUnsupported(why);
        LOG_WARN(QStringLiteral("[Core] The core cannot adopt the kill-switch group (%1); restarting it without the guard identity").arg(why));
        logRestart();
        respawnIn(respawnAfterKillMs);
        return true;
    }

    void CoreSupervisor::chooseNextProfile() {
        m_startWhenUp = Lifecycle::ResumeTargetId();
        if (m_startWhenUp < 0 || !m_policy.suspectsProfile()) return;
        LogForUser("[ERROR] " + QObject::tr("Core exits too frequently, stop automatic restart this profile."));
        m_startWhenUp = Configs::NoProfileId;
        // Also not with a restart that is asked for later.
        Lifecycle::ClearResumeTarget();
    }

    void CoreSupervisor::giveUp(const QString &cause) {
        m_startWhenUp = Configs::NoProfileId;
        Lifecycle::ClearResumeTarget();
        if (IsGuiApp()) {
            m_lastFailure = tr("The core keeps exiting, so it is no longer restarted. Use Restart core to try again.");
        } else {
            m_lastFailure = m_policy.neverConnects()
                                ? QStringLiteral("the core exited %1 times without connecting").arg(m_policy.failedStarts())
                                : QStringLiteral("the core kept exiting");
            if (!cause.isEmpty()) m_lastFailure += QStringLiteral("; last error: ") + cause;
        }
        LogForUser("[ERROR] " + m_lastFailure);
        setState(CoreState::GaveUp);
        emit coreGaveUp(m_lastFailure);
    }
}
