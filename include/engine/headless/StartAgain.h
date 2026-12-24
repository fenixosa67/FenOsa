// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QDir>
#include <QList>
#include <QString>
#include <QStringList>

namespace Fenosa {
    class FolderLock;
}

namespace Headless {
    class ExitDesk;
    class UnixSignals;
    struct LastWords;

    // How this program was started, to do it the same way once more.
    struct Invocation {
        // First of all: Qt takes its own options out of argv, and the current folder does not stay the same.
        Invocation(int argc, const char *const *argv);

        qint64 parentPid = 0; // who has started it. Windows: not known
        QString program;      // where it lay at the start, an update may put another one there
        QDir folder; // relative paths among the arguments start here
#ifdef Q_OS_WIN
        QStringList arguments; // without the program and without -wait_pid
#else
        QList<QByteArray> words; // argv, byte for byte
#endif
    };

    // After the engine has ended. Both return the exit code of this process.
#ifdef Q_OS_WIN
    // Starts a second process, which waits for the end of this one before it touches the data folder.
    int startAgain(const Invocation &start, ExitDesk &exits);
#else
    // Puts the program in the place of this process, which keeps its number: so systemd and the shell notice nothing. Returns
    // only when that has failed, or when somebody has asked for a stop meanwhile.
    int startAgain(const Invocation &start, const LastWords &lastWords, UnixSignals &stops, ExitDesk &exits, Fenosa::FolderLock &lock);
#endif
} // namespace Headless
