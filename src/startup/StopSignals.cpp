// FenOsa · 2026-12-23 · GPL-3.0
#include "include/startup/StopSignals.h"

#ifdef Q_OS_UNIX
#include <QCoreApplication>
#include <QSocketNotifier>

#include <atomic>
#include <cerrno>

#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

namespace Fenosa::StopSignals {
    namespace {
        // In the pipe each signal is one byte: its number, which is below 32, and who sent it.
        constexpr unsigned char kFromParent = 0x80, kFromSession = 0x40;

        int readEnd = -1, writeEnd = -1;
        // Asked once: a parent that ends is replaced by another process.
        std::atomic<pid_t> parent = 0, session = 0;
        static_assert(std::atomic<pid_t>::is_always_lock_free, "a signal handler reads them");

        // Only calls that POSIX, or in the case of getsid() every system we run on, allows here.
        void put(int number, siginfo_t *about, void *) {
            const int error = errno;
            auto byte = static_cast<unsigned char>(number);
            if (number == SIGHUP && about != nullptr) {
                const pid_t sender = about->si_pid; // 0: the system itself
                if (sender > 0 && sender == parent) byte |= kFromParent;
                bool ofSession = sender == 0 || sender == session || ::getsid(sender) == session;
#ifdef SI_KERNEL
                ofSession = ofSession || about->si_code == SI_KERNEL;
#endif
                if (ofSession) byte |= kFromSession;
            }
            [[maybe_unused]] const auto written = ::write(writeEnd, &byte, 1);
            errno = error;
        }

        void listen(std::function<void()> readable) {
            if (readEnd < 0) return;
            auto *notifier = new QSocketNotifier(readEnd, QSocketNotifier::Read, qApp);
            QObject::connect(notifier, &QSocketNotifier::activated, notifier, std::move(readable));
        }
    } // namespace

    bool collect(const Options &options, void (*fallback)(int)) {
        parent = ::getppid();
        session = ::getsid(0);
        int ends[2];
        if (::pipe(ends) != 0) {
            if (fallback != nullptr) {
                ::signal(SIGTERM, fallback);
                ::signal(SIGINT, fallback);
            }
            return false;
        }
        for (const int end : ends) {
            ::fcntl(end, F_SETFD, FD_CLOEXEC);
            ::fcntl(end, F_SETFL, ::fcntl(end, F_GETFL) | O_NONBLOCK); // a full pipe must not stop the handler
        }
        readEnd = ends[0];
        writeEnd = ends[1];

        struct sigaction action{};
        action.sa_sigaction = put;
        action.sa_flags = SA_RESTART | SA_SIGINFO;
        sigemptyset(&action.sa_mask);
        const auto handle = [&](int number, bool respectIgnored) {
            struct sigaction before{};
            if (respectIgnored && ::sigaction(number, nullptr, &before) == 0 && before.sa_handler == SIG_IGN) return;
            ::sigaction(number, &action, nullptr);
        };
        handle(SIGTERM, false); // whoever ignores this one gets killed without a chance to clean up
        handle(SIGINT, options.respectIgnored);
        if (options.hangup) handle(SIGHUP, options.respectIgnored);
        return true;
    }

    QList<StopSignal> take() {
        QList<StopSignal> signalsFound;
        unsigned char bytes[16];
        while (readEnd >= 0) {
            const auto count = ::read(readEnd, bytes, sizeof(bytes));
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) break;
            for (auto i = 0; i < count; i++) {
                const int number = bytes[i] & ~(kFromParent | kFromSession);
                signalsFound << StopSignal{number, (bytes[i] & kFromParent) != 0, (bytes[i] & kFromSession) != 0};
            }
        }
        return signalsFound;
    }

    void onFirst(std::function<void()> stop) {
        listen([stop = std::move(stop), done = false]() mutable {
            take();
            if (!std::exchange(done, true)) stop();
        });
    }

    void onEach(std::function<void(const StopSignal &)> handle) {
        // All are taken before the first is handled: a handler may run a loop of its own, which would find the later ones first.
        listen([handle = std::move(handle)] {
            for (const auto &one : take()) handle(one);
        });
    }
} // namespace Fenosa::StopSignals
#endif
