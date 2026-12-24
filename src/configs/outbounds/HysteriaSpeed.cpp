// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/HysteriaSpeed.h"

#include <QRegularExpression>

#include <cmath>

#include "include/configs/ParseDiagnostics.h"
#include "include/validation/Validation.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // A slow line is still not one without a speed, which is what 0 means.
        int wholeMbps(double mbps) {
            if (mbps <= 0) return 0;
            return static_cast<int>(std::max(1LL, std::llround(std::min(mbps, double(INT_MAX)))));
        }

        // 0 for an unknown unit. Only "Mbps" and its like are bits, and only when they are spelled like that.
        double bytesInUnit(const QString &unit) {
            static const QRegularExpression rate(u"^([KMGTPE])([Bb])ps$"_s);
            static const QRegularExpression size(u"^([KMGTPE])(i?)B?$"_s, QRegularExpression::CaseInsensitiveOption);
            const auto scaled = [](double step, const QString &prefix) { return std::pow(step, "KMGTPE"_L1.indexOf(prefix, 0, Qt::CaseInsensitive) + 1); };
            if (const auto found = rate.match(unit); found.hasMatch()) return scaled(1000, found.captured(1)) / (found.captured(2) == "b"_L1 ? 8 : 1);
            if (const auto found = size.match(unit); found.hasMatch()) return scaled(found.captured(2).isEmpty() ? 1000 : 1024, found.captured(1));
            return unit == "Bps"_L1 || unit.toLower() == "b"_L1 ? 1 : 0;
        }
    }

    int MbpsFromText(const QString &text, const QString &field) {
        static const QRegularExpression form(u"^(\\d+(?:\\.\\d+)?)\\s*([KMGTkmgt]?)(?:([bB])(?:ps|/s)?|ps)?$"_s);
        static const QStringList prefixes{QString(), u"K"_s, u"M"_s, u"G"_s, u"T"_s};
        int mbps = 0;
        if (const auto found = form.match(text.trimmed()); found.hasMatch()) {
            const auto prefix = found.captured(2).toUpper(), unit = found.captured(3);
            const auto power = prefix.isEmpty() && unit.isEmpty() ? prefixes.indexOf("M"_L1) : prefixes.indexOf(prefix);
            const double bits = unit == "B"_L1 ? 8 : 1;
            mbps = wholeMbps(found.captured(1).toDouble() * bits * std::pow(1000.0, power) / 1e6);
        }
        if (mbps == 0 && Validation::ToInt(text) != 0) {
            ParseDiag::Warn(field, ValidationText::tr("Not a bandwidth such as 100 Mbps or 50 MB/s, so it was ignored."), text);
        }
        return mbps;
    }

    std::optional<int> MbpsFromCore(const QJsonValue &speed) {
        constexpr double bytesInMegabit = 125'000;
        if (speed.isDouble()) {
            const double bytes = speed.toDouble();
            return bytes < 0 || bytes != std::floor(bytes) ? std::nullopt : std::optional(wholeMbps(bytes / bytesInMegabit));
        }
        static const QRegularExpression form(u"^(\\d+)\\s*(\\S+)\\s*$"_s);
        const auto found = form.match(speed.toString());
        const double unit = bytesInUnit(found.captured(2));
        bool isNumber = false;
        const auto number = found.captured(1).toULongLong(&isNumber);
        if (!isNumber || unit == 0) return {};
        return wholeMbps(double(number) * unit / bytesInMegabit);
    }
} // namespace Configs
