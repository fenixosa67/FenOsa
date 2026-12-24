// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/tests/TestSession.h"

#include "include/api/RPC.h"
#include "include/base/Threads.h"
#include "include/database/DatabaseManager.h"
#include "include/database/ProfilesRepo.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QThread>

#include <utility>

namespace Engine::Measuring {
    namespace {
        constexpr int coreWaitMs = 15000;
        constexpr int coreLookMs = 50;
        // A main thread that is shutting down never gets to what is queued for it.
        constexpr int settleWaitMs = 15000;
    }

    TestSession::TestSession(const PolicyRef &policy, const ObserverRef &observer, RunningSnapshot running)
        : front(policy), observer(observer), snapshot(std::move(running)) {}

    bool TestSession::begin(bool interactive, IfBusy ifBusy) {
        if (ifBusy == IfBusy::Wait) turn.acquire();
        else if (!turn.tryAcquire()) return false;
        newTicket();
        // Here and not on the thread that works: a stop() before that one gets going counts too.
        stopped = false;
        attended = interactive;
        return true;
    }

    void TestSession::work(const std::function<void()> &job) const {
        runOnNewThread([this, job] {
            // Right after the start of the program the core may still be on its way; a test sent now would end with nothing.
            const QDeadlineTimer deadline(coreWaitMs);
            while (!API::defaultClient->IsConnected() && !stopping() && !deadline.hasExpired()) QThread::msleep(coreLookMs);
            job();
        });
    }

    void TestSession::take(Ticket ticket, const std::function<void()> &deliver) {
        const QReadLocker locker(&taking);
        if (ticket == current) deliver();
    }

    void TestSession::settle() {
        newTicket();
        const auto *app = QCoreApplication::instance();
        if (app == nullptr || QThread::currentThread() == app->thread()) return;
        if (taking.tryLockForWrite(settleWaitMs)) taking.unlock();

        const auto reached = std::make_shared<QSemaphore>();
        runOnUiThread([reached] { reached->release(); });
        if (!reached->tryAcquire(1, settleWaitMs)) return;
        // What comes after a test may read a profile from the database.
        Configs::dataManager->profilesRepo->WaitForWrites(settleWaitMs);
    }

    int TestSession::runningId() const {
        const auto profile = running();
        return profile != nullptr ? profile->id : -1;
    }
}
