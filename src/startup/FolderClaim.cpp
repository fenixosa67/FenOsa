// FenOsa · 2026-12-23 · GPL-3.0
#include "include/startup/FolderClaim.h"

#include <QDeadlineTimer>
#include <QThread>

#include "include/base/Log.h"
#include "include/startup/FolderLock.h"
#include "include/startup/PreviousCopy.h"

namespace Fenosa {
    namespace {
        // True: nothing stands in our way, though a lock that does not work here leaves us without one.
        bool tryLock(FolderLock &lock, const QString &config, const QString &mode) {
            const auto result = lock.take(config, mode);
            if (result == FolderLock::Result::Failed) LOG_WARN(QStringLiteral("running without the data dir lock: ") + lock.problem());
            else if (!lock.problem().isEmpty()) LOG_WARN(lock.problem());
            return result != FolderLock::Result::Busy;
        }

        // Asking the previous copy for anything makes no sense: it still answers, but it is on its way out.
        bool lockAfterPrevious(FolderLock &lock, const QString &config, const QString &mode, const PreviousCopy &previous,
                               const Patience &patience) {
            for (const QDeadlineTimer enough(patience.previousCopy); !tryLock(lock, config, mode); QThread::sleep(patience.step)) {
                if (!previous.running()) return false;
                if (!enough.hasExpired()) continue;
                LOG_WARN(QStringLiteral("the data dir is still held after waiting for the restarting PID %1").arg(previous.pid()));
                return false;
            }
            return true;
        }
    } // namespace

    void warnLostRequest(const QStringList &request) {
        if (!request.isEmpty()) LOG_WARN(QStringLiteral("dropped the launch payload: %1 lines").arg(request.size()));
    }

    Claim claimFolder(FolderLock &lock, const QString &config, const QStringList &request, const PreviousCopy &previous,
                      const Neighbours &neighbours, const Patience &patience) {
        using Outcome = Claim::Outcome;
        const auto mode = QStringLiteral("gui"), headless = QStringLiteral("headless");
        bool ours = lockAfterPrevious(lock, config, mode, previous, patience);
        if (const auto owner = ours ? FolderLock::Owner() : FolderLock::owner(config); owner.mode == headless) {
            warnLostRequest(request);
            return {Outcome::TakenByHeadless, owner.pid};
        }
        for (const QDeadlineTimer enough(patience.owner); !ours;) {
            if (neighbours.handOver(request)) return {Outcome::HandedOver};
            if (enough.hasExpired()) {
                warnLostRequest(request);
                // The note in the lock may be unreadable, but a headless owner says who it is.
                if (const auto pid = neighbours.headlessPid(); pid > 0) return {Outcome::TakenByHeadless, pid};
                const auto pid = FolderLock::owner(config).pid;
                LOG_WARN(QStringLiteral("the data dir is held by PID %1, which does not answer").arg(pid));
                return {Outcome::Taken, pid};
            }
            QThread::sleep(patience.step);
            ours = tryLock(lock, config, mode);
        }
        if (!previous.running() && neighbours.trustOldSocket() && neighbours.handOver(request)) return {Outcome::HandedOver};
        return {};
    }

    Claim claimFolderHeadless(FolderLock &lock, const QString &config, const PreviousCopy &previous, const Neighbours &neighbours,
                              const Patience &patience) {
        using Outcome = Claim::Outcome;
        if (!lockAfterPrevious(lock, config, QStringLiteral("headless"), previous, patience)) {
            return {Outcome::Taken, FolderLock::owner(config).pid};
        }
        if (!previous.running() && neighbours.trustOldSocket() && neighbours.handOver({})) return {Outcome::HandedOver};
        return {};
    }
} // namespace Fenosa
