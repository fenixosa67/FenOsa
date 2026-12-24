// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QProcessEnvironment>
#include <QString>

#include <functional>

// FenOsa without a window under the care of somebody else: systemd, or the Service Control Manager (SCM) of Windows. What it tells
// them, how it hears that it shall stop, and whom it may trust. Where a function has no meaning, it does nothing or agrees.
// For the main thread, unless a function says otherwise.
namespace Sys::ServiceManager {
    // The environment for programs that FenOsa starts: without what the service manager told FenOsa alone, and without FenOsa's own
    // variables, except those that the core reads. The environment of this process stays as it is: a restart in place needs it.
    QProcessEnvironment ChildEnvironment(QProcessEnvironment env = QProcessEnvironment::systemEnvironment());

    // --- What the service manager hears. systemd: datagrams to NOTIFY_SOCKET. Windows: the status of the service.

    // Whether anybody listens.
    bool NotifyEnabled();
    // Only systemd shows the status lines.
    void NotifyReady(const QString &status);
    void NotifyStatus(const QString &status);
    void NotifyStopping(const QString &status);
    // A restart in place, which ends with the READY of the new program. After STOPPING systemd would ignore that READY and kill it.
    void NotifyReloading(const QString &status);
    // Asks for this much time from now on. Windows grants it only while the service starts.
    void NotifyExtendTimeout(qint64 usec);
    // Windows only: the start goes on.
    void NotifyStartProgress();
    // Windows only, and the very last thing that a service does: afterwards its process may be ended, or the next one started.
    // After a stop that Windows asked for the code is left out, or the recovery actions would start the service again.
    void NotifyStopped(int exitCode);

    // How often systemd wants to hear from this process. 0: never.
    qint64 WatchdogUsec();
    void NotifyWatchdog();

    // --- Whom to trust. Only Windows needs it: elsewhere the rights of files do the same.

    bool RunningAsLocalSystem();
    // Where a service keeps its data. Empty: this process is none.
    QString SystemDataDir(bool service);
    // Creates that folder, or takes an existing one, so that only the system and administrators can change anything in it. Refuses
    // links, and everything that somebody else owns or could write to, and says why. It never changes an owner.
    bool SecureDataDir(const QString &path, bool created, QString *error);
    // Who else may write to a folder that the user chose. Empty: nobody.
    QString UsersCanWriteDataDir(const QString &path);
    // Both take QLocalSocket::socketDescriptor(). The first: whether the system or an administrator asks through it.
    bool LocalClientIsAdmin(qintptr descriptor);
    // Whether this user or the system answers. Anybody can create a pipe with the name that FenOsa uses.
    bool PipeServerTrusted(qintptr descriptor, QString *why);

#ifdef Q_OS_WIN
    // --- The service itself, and all the ways in which Windows asks a program without a window to stop.

    // At the very start of the program. False: Windows did not start this process as a service.
    bool StartServiceDispatcher(int waitMs = 5000);
    bool IsService();
    // Whether this process has the full rights of an administrator.
    bool SelfElevated();

    enum class StopKind { Graceful, Fast };
    void SetStopHandler(std::function<void(StopKind)> handler);
    // Right before the event loop starts. Requests that came earlier wait for this: without a loop there is nothing to leave.
    void ArmStopHandler();
    // Not for a service. sessionEnd has to do everything before it returns.
    void InstallShutdownSignals(std::function<void()> sessionEnd);
    // Any thread: everything is saved, so Windows may end the process now.
    void SignalShutdownComplete();
#endif
}
