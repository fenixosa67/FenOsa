// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/HysteriaRules.h"

#include <QRegularExpression>

#include "include/validation/Validation.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // Nothing for a single port. The order is not looked at: the core takes a reversed range for an empty one.
        std::optional<Validation::PortRangeStyle> hysteriaRangeStyle(const QString &item) {
            using Validation::RangeSep;
            if (item.contains(u':')) return Validation::PortRangeStyle{.sep = RangeSep::Colon, .allowOpenEnds = true, .checkOrder = false};
            if (item.contains(u'-')) return Validation::PortRangeStyle{.sep = RangeSep::Dash, .allowOpenEnds = true, .checkOrder = false};
            return {};
        }

        std::optional<qint64> hopNanoseconds(const QString &time) {
            return Validation::ParseDurationNs(HysteriaHop(time));
        }
    }

    QStringList HysteriaPorts(const QStringList &items) {
        static const QRegularExpression separator(u"[:-]"_s);
        QStringList ports;
        for (const auto &item : items) {
            const auto text = item.trimmed();
            // It would become ":", which is every port there is.
            if (text.isEmpty()) continue;
            const auto ends = text.split(separator);
            ports << (ends.size() == 2 ? ends.join(u':') : text + u':' + text);
        }
        return ports;
    }

    bool IsBareHysteriaHop(const QString &time) {
        static const QRegularExpression digits(u"^[0-9]+$"_s);
        return digits.match(time.trimmed()).hasMatch();
    }

    QString HysteriaHop(const QString &time) {
        const auto text = time.trimmed();
        return IsBareHysteriaHop(text) ? text + u's' : text;
    }

    QString HysteriaDisguiseName(const QString &name) {
        const auto text = name.trimmed().toLower();
        return text == "none"_L1 || text == "plain"_L1 ? QString() : text;
    }

    namespace Checks {
        QString HysteriaPort(const QString &item) {
            const auto text = item.trimmed();
            if (text.isEmpty()) return {};
            const auto range = hysteriaRangeStyle(text);
            return range ? Validation::PortRange(text, *range) : Validation::Port(text);
        }

        QString HysteriaPortOrder(const QString &item) {
            const auto text = item.trimmed();
            const auto range = hysteriaRangeStyle(text);
            return range ? Validation::PortRangeOrder(text, *range) : QString();
        }

        QString HysteriaHopLeast(const QString &interval) {
            constexpr qint64 least = 5'000'000'000;
            const auto time = hopNanoseconds(interval).value_or(0);
            if (time <= 0 || time >= least) return {};
            return ValidationText::tr("Port hopping needs at least 5s between hops, for example 30s.");
        }

        QString HysteriaHopOrder(const QString &interval, const QString &longest) {
            const auto low = hopNanoseconds(interval);
            const auto high = hopNanoseconds(longest).value_or(0);
            if (interval.trimmed().isEmpty() || !low || high <= 0) return {};
            if (*low == 0) return ValidationText::tr("Needs a Hop Interval above 0 as well, for example 30s with a maximum of 60s.");
            return *low <= high ? QString() : ValidationText::tr("Must not be shorter than Hop Interval.");
        }

        QString HysteriaHopIgnored(const QString &interval, const QString &longest) {
            if (!interval.trimmed().isEmpty() || hopNanoseconds(longest).value_or(0) <= 0) return {};
            return ValidationText::tr("Ignored without a Hop Interval; set one as well, for example 30s with a maximum of 60s.");
        }

        QString HysteriaPacketSizes(int least, int most) {
            constexpr int limit = 2048;
            if (least < 0 || most < 0 || least > limit || most > limit) {
                return ValidationText::tr("Packet sizes must be from 0 to 2048; 0 uses the default.");
            }
            const int low = least == 0 ? 512 : least, high = most == 0 ? 1200 : most;
            if (low <= high) return {};
            return ValidationText::tr("The minimum packet size must not exceed the maximum; 0 means the default, 512 for the minimum and 1200 for the maximum.");
        }

        QString HysteriaAuth(const QString &type, const QString &auth) {
            if (type != "BASE64"_L1 || auth.isEmpty()) return {};
            // The core is strict: no blanks around it, and "=" at the end where it belongs.
            const bool isStrict = auth == auth.trimmed() && auth.size() % 4 == 0;
            if (isStrict && Validation::Base64(auth).isEmpty()) return {};
            return ValidationText::tr("Not valid base64. Choose STRING as the authentication type for a plain-text payload.");
        }
    }
} // namespace Configs
