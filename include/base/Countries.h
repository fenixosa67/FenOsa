// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QString>

// Countries by their two-letter ISO 3166 codes.
namespace Countries {
    // From an English name in any of the usual spellings; empty when there is no such country.
    QString CodeOf(const QString &name);
    // In English; empty for a code that no country has.
    QString NameOf(const QString &code);
    // As an emoji; empty for anything but two letters.
    QString FlagOf(const QString &code);
}
