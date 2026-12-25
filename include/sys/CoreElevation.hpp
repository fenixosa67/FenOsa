// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QProcessEnvironment>
#include <QString>

#include <functional>

class QObject;

// How the core gets administrator rights on Windows although FenOsa itself runs without them. The user agrees once, in the UAC
// prompt. After that a scheduled task of that user can start a protected copy of the core with those rights at any time. Linux and
// macOS mark the core's file instead, so there is nothing to do here for them.
namespace Sys::CoreElevation {
    enum class Status {
        Unsupported, // not Windows
        NotGranted,
        Stale, // granted for a core that an update has replaced: Renew() helps, or the user has to agree again
        Granted,
    };

    // Names the task to the core that FenOsa starts: that one runs the task and passes on what it says.
    inline constexpr const char *kTaskEnv = "FENOSA_ELEVATION_TASK";

#ifdef Q_OS_WIN
    // Looks once and remembers the answer until Invalidate(). Any thread.
    Status CurrentStatus();
    void Invalidate();
    // The user is an administrator and FenOsa runs without those rights. Anyone else would grant them to another account.
    bool CanGrant();

    // After an update: the protected copy of the core replaces itself by the new one, without a question. It takes only what is signed
    // like a release. Waits for it, a few seconds at most as a rule; does nothing when there is nothing to renew.
    void Renew();

    // Names the task if there is a need and a valid grant; a name that was already there never stays.
    void ApplyEnvironment(QProcessEnvironment &env);

    // What the core said about its rights, each time it says so.
    void NoteCoreReport(bool throughGrant, bool privileged);
    // The grant is valid and yet the last core started through it had no rights: another grant would not help.
    bool GrantIneffective();

    // FenOsa starts itself once more with administrator rights to do the work, and that helper answers with its exit code.
    enum HelperExit : int {
        HelperOk = 0,
        HelperNotElevated = 2,
        HelperWrongUser = 3,
        HelperBadArguments = 4,
        HelperCopyFailed = 10,
        HelperTaskFailed = 11,
        HelperRemoveFailed = 12,
    };

    // These wait for the user and the helper. The result is a HelperExit, or -1 if the user said no.
    int Grant();
    int Revoke();
    // The same without waiting. `done` runs on the thread of `context`, or never if that is gone by then.
    void GrantAsync(QObject *context, std::function<void(int code)> done);
    void RevokeAsync(QObject *context, std::function<void(int code)> done);
    // The result in words for the user.
    QString ResultText(int code);

    // For main(): whether this process is the helper, and its work. The result is the exit code.
    bool IsHelperInvocation(int argc, char *argv[]);
    int RunHelper(int argc, char *argv[]);

    // Keeps an eye on the core with administrator rights, which is no child process of FenOsa. As long as it is watched, Windows gives
    // its number to nobody else. nullptr if there is no such process. Any thread.
    void *OpenWatch(qint64 pid);
    // Whether it has ended, after waiting for that at most so long. True for nullptr.
    bool WaitWatch(void *watch, int waitMs);
    void CloseWatch(void *watch);
#else
    inline Status CurrentStatus() { return Status::Unsupported; }
    inline void Invalidate() {}
    inline bool CanGrant() { return false; }
    inline void Renew() {}
    inline void ApplyEnvironment(QProcessEnvironment &env) { env.remove(QLatin1String(kTaskEnv)); }
    inline void NoteCoreReport(bool, bool) {}
    inline bool GrantIneffective() { return false; }
    inline void *OpenWatch(qint64) { return nullptr; }
    inline bool WaitWatch(void *, int) { return true; }
    inline void CloseWatch(void *) {}
#endif
}
