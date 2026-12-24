// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QLatin1String>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <optional>

namespace Headless {
    // Options and environment variables whose value is one of a few words.
    template <typename Meaning>
    struct Word {
        const char *text;
        Meaning meaning;
    };

    inline constexpr Word<bool> kSwitchWords[] = {
        {"1", true}, {"true", true}, {"yes", true}, {"on", true}, {"0", false}, {"false", false}, {"no", false}, {"off", false},
    };

    // Upper and lower case, and blanks around the word, do not matter.
    template <typename Meaning, size_t N>
    std::optional<Meaning> meaningOf(const QString &text, const Word<Meaning> (&words)[N]) {
        const auto wanted = text.trimmed().toLower();
        for (const auto &word : words) {
            if (wanted == QLatin1String(word.text)) return word.meaning;
        }
        return std::nullopt;
    }

    // "a, b or c", for messages.
    template <typename Meaning, size_t N>
    QString listOf(const Word<Meaning> (&words)[N]) {
        QStringList texts;
        for (const auto &word : words) texts << QLatin1String(word.text);
        const auto last = texts.takeLast();
        return texts.join(QStringLiteral(", ")) + QStringLiteral(" or ") + last;
    }
} // namespace Headless
