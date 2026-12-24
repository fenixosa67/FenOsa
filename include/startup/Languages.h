// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QLocale>
#include <QString>

namespace Fenosa {
    // The number is what the settings store: append, never renumber. 2, 3 and 5 were Chinese, Persian and Arabic.
    enum class Language { System = 0, English = 1, Russian = 4 };

    // The translation that ships for this choice, such as "ru_RU". Empty: English, the language of the source texts.
    QString translationFor(Language choice, const QLocale &system = QLocale::system());

    // Loads the texts and sets the formats of numbers and dates. A file in the folder "translations" beside the program goes
    // before the built-in one, so a translation can be tried without a build.
    void useLanguage(Language choice);
} // namespace Fenosa
