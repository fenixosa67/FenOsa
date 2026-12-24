// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/supervisor/LastWords.h"

#include <QRegularExpression>

#include <algorithm>
#include <utility>

namespace Engine {
    void LastWords::add(quint64 launch, const QByteArray &output) {
        if (launch != m_launch) {
            *this = {};
            m_launch = launch;
        }
        if (!m_panic.isEmpty()) return; // what follows is its stack
        m_unfinished += output;
        qsizetype start = 0;
        for (qsizetype end; (end = m_unfinished.indexOf('\n', start)) >= 0; start = end + 1) {
            addLine(m_unfinished.sliced(start, end - start));
        }
        m_unfinished.remove(0, start);
        // No message is that long, and it would only grow.
        constexpr qsizetype longestLine = 4096;
        if (m_unfinished.size() > longestLine) m_unfinished.clear();
    }

    QString LastWords::of(quint64 launch) {
        if (launch != m_launch) return {};
        addLine(std::exchange(m_unfinished, {}));
        return m_panic.isEmpty() ? m_message : m_panic;
    }

    void LastWords::addLine(QByteArray line) {
        if (!m_panic.isEmpty()) return;
        if (line.endsWith('\r')) line.chop(1);
        // Indented lines belong to a stack.
        if (line.isEmpty() || line.startsWith(' ') || line.startsWith('\t')) return;
        // "2026/12/23 10:20:30.123 ", as Go's log puts it before a message, and "rax    0x7ff61234" in a dump of registers.
        static const QRegularExpression logTime(QStringLiteral(R"(^\d{4}/\d{2}/\d{2} \d{2}:\d{2}:\d{2}(\.\d+)? )"));
        static const QRegularExpression registerValue(QStringLiteral(R"(^[a-z][a-z0-9]{0,7}\s+0x[0-9a-f]+$)"));
        const QString text = Shortened(QString::fromUtf8(line).remove(logTime));
        if (IsPanic(text)) {
            m_panic = text;
        } else if (!text.isEmpty() && !text.startsWith(QLatin1String("goroutine ")) && !registerValue.match(text).hasMatch()) {
            m_message = text;
        }
    }

    QString LastWords::Shortened(const QString &text) {
        constexpr qsizetype longest = 300;
        QString line = text;
        std::ranges::replace_if(line, [](QChar c) { return c.category() == QChar::Other_Control; }, QChar(u' '));
        line = line.simplified();
        return line.size() <= longest ? line : line.first(longest - 3) + QStringLiteral("...");
    }

    bool LastWords::IsPanic(const QString &line) {
        for (const auto *start : {"Core panicked:", "panic:", "fatal error:"}) {
            if (line.startsWith(QLatin1String(start))) return true;
        }
        return false;
    }
}
