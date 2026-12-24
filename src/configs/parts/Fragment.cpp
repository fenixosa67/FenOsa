// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/parts/Fragment.h"

#include <limits>

#include "include/database/DatabaseManager.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // The core copies pieces through a buffer of a kilobyte, which has to hold a header as well.
        constexpr qint64 largestPiece = 1019;

        QString orUsual(const QString &own, const QString &usual) {
            const auto text = own.trimmed();
            return text.isEmpty() ? usual : text;
        }

        QString pieceSize() { return orUsual(Settings().fragment_size, u"10-100"_s); }
        QString pieceSleep() { return orUsual(Settings().fragment_sleep, u"2-5"_s); }

        QString sizeProblem(const QString &size) {
            const auto problem = Validation::IntOrRange(size, 0, largestPiece);
            if (!problem.isEmpty()) return problem;
            const auto largest = Validation::ToInt(size.section(u'-', -1));
            return largest.value_or(0) > 0 ? QString() : ValidationText::tr("The largest fragment must be at least 1 byte, for example 10-100.");
        }
    }

    bool IsFragmentingByDialer() {
        return Settings().fragment_implementation == "custom"_L1;
    }

    QString FragmentSettingsError() {
        if (!IsFragmentingByDialer()) return {};
        const auto size = pieceSize(), sleep = pieceSleep();
        if (const auto problem = sizeProblem(size); !problem.isEmpty()) {
            return ValidationText::tr("The TLS fragment size \"%1\" in the TLS settings is invalid. %2").arg(size, problem);
        }
        if (const auto problem = Validation::IntOrRange(sleep, 0, std::numeric_limits<qint64>::max()); !problem.isEmpty()) {
            return ValidationText::tr("The TLS fragment sleep \"%1\" in the TLS settings is invalid. %2").arg(sleep, problem);
        }
        return {};
    }

    QJsonObject DialerFragment() {
        return {{u"enabled"_s, true}, {u"size"_s, pieceSize()}, {u"sleep"_s, pieceSleep()}};
    }
} // namespace Configs
