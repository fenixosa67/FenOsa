// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QString>

namespace Engine {
    // Finds in the error output of a core the line that says why it went down: the first line of a Go panic, else the last
    // line that is a message at all. For one launch of the core after another.
    class LastWords {
    public:
        // The output comes in pieces of any size.
        void add(quint64 launch, const QByteArray &output);
        // Once the core is gone. Empty when it said nothing of use.
        QString of(quint64 launch);

        // One line of at most 300 characters.
        static QString Shortened(const QString &text);
        static bool IsPanic(const QString &line);

    private:
        void addLine(QByteArray line);

        quint64 m_launch = 0;
        QByteArray m_unfinished;
        QString m_panic;
        QString m_message;
    };
}
