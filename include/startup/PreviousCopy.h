// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QStringList>
#include <QtTypes>

namespace Fenosa {
    // The copy of the program that restarted into this one. It names itself with -wait_pid= and keeps the data folder until its end.
    class PreviousCopy {
    public:
        // Takes the option out of the arguments, so it is not handed on at the next restart. Windows: waits half a minute for
        // the copy to end.
        explicit PreviousCopy(QStringList &arguments);
        ~PreviousCopy();
        Q_DISABLE_COPY_MOVE(PreviousCopy)

        [[nodiscard]] qint64 pid() const { return m_pid; } // 0: an ordinary start
        [[nodiscard]] bool running() const;

    private:
        qint64 m_pid = 0;
        void *m_process = nullptr; // Windows: the handle, which holds on to the number of the process
    };
} // namespace Fenosa
