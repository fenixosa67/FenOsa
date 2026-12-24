// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QList>
#include <QString>

// The last lines of the user's log, for GET /v1/logs of the API. Any thread.
namespace Logging {
    struct BufferedLine {
        quint64 seq = 0; // 1, 2, 3, ... for as long as the program runs
        qint64 time = 0; // seconds since 1970
        QString text;
    };

    struct BufferedSlice {
        QList<BufferedLine> lines; // oldest first
        quint64 newestSeq = 0;     // 0 before the first line
        quint64 oldestSeq = 0;     // 0 when nothing is held
        bool more = false;         // newer ones are held than the last of `lines`
    };

    void BufferUserLog(const QString &text);
    BufferedSlice BufferedLinesAfter(quint64 seq, int most);
    BufferedSlice BufferedTail(int most);
    quint64 BufferedNewestSeq();
}
