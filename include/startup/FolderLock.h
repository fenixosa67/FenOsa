// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>
#include <QtTypes>

namespace Fenosa {
    // One data folder, one program. The system drops the lock with the process, however that ends; the file .lock stays and
    // tells who has, or had, the folder.
    class FolderLock {
    public:
        struct Owner {
            QString mode; // "gui", "headless", "dump-configs"; empty: unknown
            qint64 pid = 0;
            qint64 since = 0; // seconds since 1970

            // "headless (PID 12, since 2026-12-23 10:00:00)"
            [[nodiscard]] QString text() const;
        };

        enum class Result { Taken, Busy, Failed };

        FolderLock() = default;
        ~FolderLock() { release(); }
        Q_DISABLE_COPY_MOVE(FolderLock)

        // Taken: ours, even when the file did not take the note about us; problem() has the reason then, as for Failed.
        Result take(const QString &config, const QString &mode);
        void release();

        [[nodiscard]] bool held() const { return m_file != kNone; }
        [[nodiscard]] const QString &problem() const { return m_problem; }

        static QString path(const QString &config);
        // Works while the folder is taken, and may tell of a program that has ended.
        static Owner owner(const QString &config);

    private:
        // A handle of Windows or a descriptor of Unix.
        static constexpr qintptr kNone = -1;
        qintptr m_file = kNone;
        QString m_problem;
    };
} // namespace Fenosa
