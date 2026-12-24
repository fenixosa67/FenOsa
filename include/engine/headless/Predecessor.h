// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QList>
#include <QProcessEnvironment>

namespace Headless {
    // What a process that starts itself again in place tells the one that follows: see startAgain(). In private environment
    // variables, because these survive exec().
    struct LastWords {
        bool keepsRestarting = false; // the next restart is one in place, too, without another look at who has started us
        bool hadTerminal = false;     // it may be gone by now, and that would be a reason to stop
        bool reloading = false;       // the service manager was told RELOADING and waits for READY

        // As "NAME=value".
        [[nodiscard]] QList<QByteArray> variables() const;
    };

    // The process before this one, if this is a restart in place. As long as nobody takes over its open reload, the end of this
    // object closes it: a start that fails must not leave the service manager waiting.
    class Predecessor {
    public:
        // env: taken at the start. The variables themselves are removed, neither the core nor a later restart may inherit them.
        explicit Predecessor(const QProcessEnvironment &env);
        ~Predecessor();
        Q_DISABLE_COPY_MOVE(Predecessor)

        [[nodiscard]] bool exists() const { return m_exists; }
        [[nodiscard]] bool hadTerminal() const { return m_hadTerminal; }
        // True once, when there is an open reload. The caller looks after it from then on.
        bool takeReload();

    private:
        bool m_exists;
        bool m_hadTerminal;
        bool m_reloading;
    };
} // namespace Headless
