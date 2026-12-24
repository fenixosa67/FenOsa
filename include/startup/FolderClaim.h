// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <QStringList>
#include <QtTypes>

#include <chrono>
#include <functional>

namespace Fenosa {
    class FolderLock;
    class PreviousCopy;
    struct DataFolder;

    struct Claim {
        enum class Outcome {
            Ours, // also when the lock does not work here at all: the program runs without it then
            HandedOver, // the owner has our request and shows its window
            Taken,
            TakenByHeadless, // it has no window to show and takes no requests
        };
        Outcome outcome = Outcome::Ours;
        qint64 pid = 0; // of the owner, when it is known
    };

    // How this start reaches the copy that owns the folder.
    struct Neighbours {
        // Gives the owner the lines; without any it just shows itself. False: nobody trustworthy listens.
        std::function<bool(const QStringList &)> handOver;
        // The process of a headless owner that answers, else 0.
        std::function<qint64()> headlessPid;
        // Versions before the lock can only be found by their socket. May its name be believed?
        std::function<bool()> trustOldSocket = [] { return true; };

        static Neighbours of(const DataFolder &folder);
        static Neighbours ofHeadless(const DataFolder &folder);
    };

    struct Patience {
        std::chrono::milliseconds previousCopy{60'000}; // for the copy that restarted into this one to go
        std::chrono::milliseconds owner{10'000}; // for the owner to answer, or to leave: it may be starting or ending just now
        std::chrono::milliseconds step{100};
    };

    // Until the answer is Ours nothing in the folder may be touched. A headless start asks nobody and has no request to give.
    Claim claimFolder(FolderLock &lock, const QString &config, const QStringList &request, const PreviousCopy &previous,
                      const Neighbours &neighbours, const Patience &patience = {});
    Claim claimFolderHeadless(FolderLock &lock, const QString &config, const PreviousCopy &previous, const Neighbours &neighbours,
                              const Patience &patience = {});

    // Writes to the log that a request got lost, not what was in it: that may be the link of a subscription.
    void warnLostRequest(const QStringList &request);
} // namespace Fenosa
