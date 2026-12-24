// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/files/VpnFileParts.h"

#include "include/validation/Validation.h"

#include <QObject>

namespace Configs::VpnFile {
    namespace {
        // The word at `at`, which is moved behind it.
        QString takeWord(QStringView text, qsizetype &at) {
            QString word;
            QChar quote; // null outside of quotes
            for (; at < text.size(); ++at) {
                const auto c = text[at];
                if (quote.isNull() && c.isSpace()) break;
                if (quote.isNull() ? c == u'"' || c == u'\'' : c == quote) {
                    quote = quote.isNull() ? c : QChar();
                    continue;
                }
                // In double quotes the backslash protects only a quote and itself, in single ones nothing.
                const auto next = at + 1 < text.size() ? text[at + 1] : QChar();
                const bool escapes = c == u'\\' && at + 1 < text.size() && (quote.isNull() || (quote == u'"' && (next == u'"' || next == u'\\')));
                word += escapes ? next : c;
                if (escapes) ++at;
            }
            return word.replace(u'\n', u' ');
        }
    }

    QStringList Words(QStringView text) {
        QStringList words;
        for (qsizetype at = 0; at < text.size();) {
            if (text[at].isSpace()) {
                ++at;
            } else if (text[at] == u'#' || text[at] == u';') {
                const auto lineEnd = text.indexOf(u'\n', at);
                at = lineEnd < 0 ? text.size() : lineEnd;
            } else {
                words << takeWord(text, at);
            }
        }
        return words;
    }

    void Remarks::add(const QString &sentence) const {
        if (list != nullptr) list->append(sentence);
    }

    bool Remarks::accept(const QString &option, const QString &value, const QString &problem) const {
        if (!problem.isEmpty()) add(QObject::tr("Ignored %1 %2: %3").arg(option, value, problem));
        return problem.isEmpty();
    }

    QString Remarks::duration(const QString &option, const QString &value) const {
        bool bare = false;
        const auto seconds = value.toLongLong(&bare);
        if (bare && seconds >= 0) return seconds > 0 ? QString::number(seconds) + u's' : QString();
        if (!bare && Validation::Duration(value, {.empty = Validation::Empty::Required}).isEmpty()) return value;
        add(QObject::tr("Ignored an unreadable value: %1 %2").arg(option, value));
        return {};
    }
}
