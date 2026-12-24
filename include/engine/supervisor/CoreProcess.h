// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QProcess>
#include <QString>

#include <atomic>
#include <memory>
#include <mutex>

namespace Engine {
    // The process of FenOsaCore, started again and again. On Windows it may be only a stub, which starts the real core
    // with administrator rights and ends with it.
    // Lives in the thread of the core; what is marked with (any) can be used from any other.
    class CoreProcess final : public QProcess {
    public:
        // The core connects to that channel.
        CoreProcess(const QString &path, const QString &channel, bool isDebugging);

        void launch();
        void relaunch();
        // Waits so long at the most, for the elevated core too.
        void end(int waitMs = 30000);

        // (any) Grows with every launch, to tell what belongs to which.
        quint64 number() const { return m_number; }
        // (any) Whether this launch was to join the group of the kill switch, on Linux and macOS.
        bool isInGuardGroup() const { return m_isInGuardGroup; }
        // (any) Whether this launch was to get administrator rights, on Windows.
        bool isElevated() const { return m_isElevated; }
        // (any) The core has told its own number. True when it was another one than known.
        bool noteElevatedPid(qint64 pid, quint64 launch);
        // (any) Of the elevated core while it runs, else of this process.
        qint64 corePid() const;

        // Until the next launch.
        void noteFailedStart() { m_hasNotStarted = true; }
        bool hasNotStarted() const { return m_hasNotStarted; }
        // The end of the process is part of relaunch().
        bool isRelaunching() const { return m_isRelaunching; }

    private:
        void waitForElevated(int waitMs) const;

        QString m_channel;
        bool m_isDebugging;
        bool m_hasNotStarted = false;
        bool m_isRelaunching = false;
        std::atomic<quint64> m_number = 0;
        std::atomic<bool> m_isInGuardGroup = false;
        std::atomic<bool> m_isElevated = false;

        struct Elevated {
            qint64 pid = 0;
            std::shared_ptr<void> watch; // keeps the number from being given to another process
        };
        mutable std::mutex m_elevatedMutex;
        Elevated m_elevated;
    };
}
