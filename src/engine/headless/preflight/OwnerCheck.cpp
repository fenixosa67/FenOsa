// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/InstanceClient.h"
#include "include/engine/headless/preflight/Checks.h"
#include "include/startup/FolderLock.h"
#include "include/sys/ProcessName.hpp"

#ifdef Q_OS_UNIX
#include <cerrno>

#include <signal.h>
#include <sys/types.h>
#endif

namespace Headless::Preflight {
    namespace {
        // The note about the owner stays when the program ends, and by now its number may belong to another program.
        bool isRunningFenOsa(qint64 pid) {
            if (pid <= 0) return false;
#ifdef Q_OS_UNIX
            const auto process = pid_t(pid);
            if (qint64(process) != pid) return false;
            if (::kill(process, 0) != 0 && errno != EPERM) return false;
            // Some process it is. Not every system tells everybody the name.
            const auto name = Sys::ProcessName(pid);
            if (name.isEmpty()) return true;
#else
            const auto name = Sys::ProcessName(pid);
#endif
            return name.contains(QLatin1String("fenosa"), Qt::CaseInsensitive);
        }

        QString statusText(const Owner &owner) {
            if (!owner.hasStatus) return {};
            const auto listen = owner.apiListen.isEmpty() ? QString() : QStringLiteral(" (") + owner.apiListen + QLatin1Char(')');
            return QStringLiteral("; connection %1, API %2").arg(owner.connection, owner.apiState) + listen;
        }

        // It has answered.
        Finding describeRunning(const Owner &owner, const Fenosa::FolderLock::Owner &note) {
            const auto name = note.pid == owner.pid ? note.text() : QStringLiteral("headless (PID %1)").arg(owner.pid);
            return {Verdict::Info, QStringLiteral("instance: running: ") + name + statusText(owner), {}};
        }

        // It runs and holds the folder, but only a headless one answers questions. remark: for the end of the line.
        Finding describeSilent(const Fenosa::FolderLock::Owner &note, const QString &remark) {
            const auto who = QStringLiteral("instance: ") + note.text();
            if (note.mode == QLatin1String("gui")) {
                return {Verdict::Warning,
                        QStringLiteral("instance: the FenOsa window holds this data dir: %1; FenOsa --headless exits 3 while it runs").arg(note.text()),
                        {QStringLiteral("quit the FenOsa window, or pass another --data-dir")}};
            }
            if (note.mode == QLatin1String("headless")) {
                return {Verdict::Info, who + QStringLiteral(" holds the data dir but did not answer (still starting, or busy)") + remark, {}};
            }
            return {Verdict::Info, who + QStringLiteral(" holds the data dir") + remark, {}};
        }

        Finding findOwner(const Fenosa::DataFolder &folder, Owner &owner) {
            if (!folder.root.exists()) return {Verdict::Ok, QStringLiteral("instance: none (no data dir yet)"), {}};
            const auto note = Fenosa::FolderLock::owner(folder.config);
            const auto answer = InstanceClient::processOf(folder.root, QStringLiteral("--check"), ownerAnswerMs);
            if (answer.value_or(0) > 0) {
                owner.pid = *answer;
                owner.who = QStringLiteral("the headless FenOsa of this data dir");
                owner.askStatus(folder.root);
                return describeRunning(owner, note);
            }
            const auto remark = answer ? QStringLiteral("; something that is not a headless FenOsa answered on its instance socket") : QString();
            if (note.pid <= 0) return {Verdict::Ok, QStringLiteral("instance: none") + remark, {}};
            if (!isRunningFenOsa(note.pid)) {
                return {Verdict::Ok, QStringLiteral("instance: none (the last owner, PID %1, has exited)").arg(note.pid) + remark, {}};
            }
            owner.pid = note.pid;
            owner.who = note.mode == QLatin1String("gui") ? QStringLiteral("the FenOsa window that uses this data dir")
                                                          : QStringLiteral("the owner of this data dir");
            return describeSilent(note, remark);
        }
    } // namespace

    void checkOwner(Survey &survey) {
        survey.report.add(findOwner(survey.subject.folder, survey.owner));
    }
} // namespace Headless::Preflight
