// FenOsa · 2026-12-22 · GPL-3.0
#include "include/base/LogBuffer.h"

#include <QDateTime>
#include <QStringList>

#include <algorithm>
#include <deque>
#include <mutex>

namespace Logging {
    namespace {
        QString shortened(QStringView line) {
            constexpr qsizetype longest = 8192;
            if (line.size() <= longest) return line.toString();
            line.truncate(longest - 1);
            if (line.back().isHighSurrogate()) line.chop(1);
            return line.toString() + u'…';
        }

        class Buffer {
        public:
            void add(const QStringList &texts) {
                const auto time = QDateTime::currentSecsSinceEpoch();
                const std::lock_guard lock(m_mutex);
                for (const auto &text : texts) {
                    m_lines.push_back({++m_newest, time, text});
                    m_characters += text.size();
                    while (m_lines.size() > 5000 || m_characters > 2 * 1024 * 1024) {
                        m_characters -= m_lines.front().text.size();
                        m_lines.pop_front();
                    }
                }
            }

            BufferedSlice after(quint64 seq, int most) const {
                const std::lock_guard lock(m_mutex);
                // The numbers held have no gaps, so the first wanted line is found by counting.
                const quint64 newer = seq < m_newest ? m_newest - seq : 0;
                return slice(std::min<quint64>(newer, m_lines.size()), most);
            }

            BufferedSlice tail(int most) const {
                const std::lock_guard lock(m_mutex);
                return slice(std::min<size_t>(std::max(most, 0), m_lines.size()), most);
            }

            quint64 newest() const {
                const std::lock_guard lock(m_mutex);
                return m_newest;
            }

        private:
            // From the last `count` lines the first `most`.
            BufferedSlice slice(size_t count, int most) const {
                BufferedSlice result;
                const auto first = m_lines.end() - static_cast<std::ptrdiff_t>(count);
                const auto last = first + static_cast<std::ptrdiff_t>(std::min<size_t>(count, std::max(most, 0)));
                result.lines = QList<BufferedLine>(first, last);
                result.newestSeq = m_newest;
                result.oldestSeq = m_lines.empty() ? 0 : m_lines.front().seq;
                result.more = last != m_lines.end();
                return result;
            }

            mutable std::mutex m_mutex;
            std::deque<BufferedLine> m_lines;
            qsizetype m_characters = 0;
            quint64 m_newest = 0;
        };

        // Never destroyed: other static objects may still log when the program ends.
        Buffer &buffer() {
            static auto *const instance = new Buffer;
            return *instance;
        }
    }

    void BufferUserLog(const QString &text) {
        QStringList lines;
        for (auto line : QStringView(text).split(u'\n')) {
            if (line.endsWith(u'\r')) line.chop(1);
            if (!line.isEmpty()) lines << shortened(line);
        }
        if (!lines.isEmpty()) buffer().add(lines);
    }

    BufferedSlice BufferedLinesAfter(quint64 seq, int most) {
        return buffer().after(seq, most);
    }

    BufferedSlice BufferedTail(int most) {
        return buffer().tail(most);
    }

    quint64 BufferedNewestSeq() {
        return buffer().newest();
    }
}
