// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/Console.h"

#include <cstdio>

namespace Headless {
    namespace {
        void writeLine(FILE *stream, const QByteArray &line) {
#ifdef Q_OS_WIN
            // A program for windows that nobody listens to has no streams.
            if (_fileno(stream) < 0) return;
#endif
            std::fwrite(line.constData(), 1, size_t(line.size()), stream);
            std::fputc('\n', stream);
            std::fflush(stream);
        }
    } // namespace

    void printLine(const QString &line) {
        writeLine(stdout, line.toLocal8Bit());
    }

    void printJson(const QByteArray &json) {
        writeLine(stdout, json);
    }

    void printNote(const QString &note) {
        writeLine(stderr, note.toLocal8Bit());
    }
} // namespace Headless
