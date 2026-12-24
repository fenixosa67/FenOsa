// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/FrontEnd.h"

#include <QReadWriteLock>
#include <QSemaphore>

#include <atomic>
#include <functional>
#include <memory>

namespace Configs {
    class Profile;
}

namespace Engine::Measuring {
    // The core runs one set of tests at a time. This is whose turn it is, whether it was stopped, and which answers still count.
    class TestSession {
    public:
        // Any thread; the running profile, or null.
        using RunningSnapshot = std::function<std::shared_ptr<Configs::Profile>()>;

        enum class IfBusy { Refuse, Wait };

        // What an answer of the core belongs to: the names of outbounds repeat from batch to batch.
        using Ticket = quint64;

        TestSession(const PolicyRef &policy, const ObserverRef &observer, RunningSnapshot running);
        Q_DISABLE_COPY_MOVE(TestSession)

        // Any thread. False: somebody else has it. After true there has to be an end(), from whatever thread.
        bool begin(bool interactive, IfBusy ifBusy = IfBusy::Refuse);
        void end() { turn.release(); }
        [[nodiscard]] bool busy() const { return turn.available() == 0; }

        // On a thread of its own, once the core can be asked.
        void work(const std::function<void()> &job) const;

        // Holds until the next begin().
        void stop() { stopped = true; }
        [[nodiscard]] bool stopping() const { return stopped; }

        // From now on the answers to earlier questions do not count any more.
        void newTicket() { ++current; }
        [[nodiscard]] Ticket ticket() const { return current; }
        // Runs `deliver` only while the ticket is the current one. settle() waits for it.
        void take(Ticket ticket, const std::function<void()> &deliver);

        // Returns once every result that was taken is set in its profile and saved. No more are taken for the last ticket.
        void settle();

        // A person started it. An unattended run asks nothing.
        [[nodiscard]] bool interactive() const { return attended; }
        [[nodiscard]] const PolicyRef &policy() const { return front; }
        [[nodiscard]] const ObserverRef &view() const { return observer; }
        [[nodiscard]] std::shared_ptr<Configs::Profile> running() const { return snapshot(); }
        [[nodiscard]] int runningId() const; // -1: nothing runs

    private:
        PolicyRef front;
        ObserverRef observer;
        RunningSnapshot snapshot;

        QSemaphore turn{1}; // not a mutex: it is given back on another thread than it was taken on
        std::atomic<bool> stopped{false};
        std::atomic<bool> attended{true};
        std::atomic<Ticket> current{0};
        QReadWriteLock taking; // for reading while an answer is delivered
    };
}
