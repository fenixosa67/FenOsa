// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QString>

namespace Headless {
    // For the person or the script that has started the program: lines that they read, as opposed to those of the log.

    // The answer, on stdout.
    void printLine(const QString &line);
    void printJson(const QByteArray &json);
    // Everything that is not part of the answer, on stderr.
    void printNote(const QString &note);
} // namespace Headless
