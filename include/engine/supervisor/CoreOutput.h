// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/engine/supervisor/LastWords.h"

#include <QByteArray>
#include <QString>

namespace Engine {
    // What the core prints: shown in the log, and searched for the few lines that ask for something to be done. For the
    // thread on which the core's process lives.
    class CoreOutput {
    public:
        void standardOutput(const QByteArray &output);
        void standardError(quint64 launch, const QByteArray &output);
        QString lastWords(quint64 launch) { return m_lastWords.of(launch); }

    private:
        // More lines than the log keeps would only push out everything else.
        bool isFlooding(qsizetype moreLines);

        LastWords m_lastWords;
        qint64 m_countedSince = 0;
        qsizetype m_lines = 0;
    };

#ifdef Q_OS_MACOS
    // A core that crashed with Tun on leaves the system asking a DNS server that is gone. It has kept a record of what was
    // set before, and is run once more to put that back.
    void RestoreSystemDns(const QString &corePath);
#endif
}
