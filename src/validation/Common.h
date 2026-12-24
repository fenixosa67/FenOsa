// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/validation/Validation.h"
#include "include/validation/ValidationText.h"

#include <QStringView>

#include <algorithm>

// Shared by the files of this folder.
namespace Validation::Detail {
    // Only ASCII: QChar::isDigit and isLetter also accept other scripts, and the cores do not.
    inline bool isDigit(char32_t c) {
        return c >= U'0' && c <= U'9';
    }

    inline bool isLetterOrDigit(char32_t c) {
        return isDigit(c) || ((c | 0x20) >= U'a' && (c | 0x20) <= U'z' && c < 0x80);
    }

    inline int hexValue(char32_t c) { // -1: not one
        if (isDigit(c)) return static_cast<int>(c - U'0');
        return isLetterOrDigit(c) && (c | 0x20) <= U'f' ? static_cast<int>((c | 0x20) - U'a') + 10 : -1;
    }

    inline bool allDigits(QStringView text) {
        return !text.isEmpty() && std::ranges::all_of(text, [](QChar c) { return isDigit(c.unicode()); });
    }

    // What every check begins with: the trimmed text, and the answer when there is none.
    struct Value {
        Value(const QString &raw, Empty empty) : text(raw.trimmed()), missing(text.isEmpty()) {
            if (missing && empty == Empty::Required) answer = ValidationText::tr("This field is required.");
        }

        QString text;
        bool missing;
        QString answer;
    };

    inline QString shortened(const QString &text) {
        return text.size() > 40 ? text.first(40) + QChar(0x2026) : text;
    }
}
