// FenOsa · 2026-12-23 · GPL-3.0
#include "Common.h"

#include <QJsonDocument>
#include <QRegularExpression>

#include <cmath>
#include <limits>

using namespace Qt::StringLiterals;

namespace Validation {
    using namespace Detail;

    namespace {
        constexpr qint64 second = 1'000'000'000;

        struct Unit {
            QStringView name;
            qint64 nanoseconds;
        };

        // The largest first. The micro sign and the Greek letter look the same.
        constexpr Unit units[] = {{u"d", 86400 * second}, {u"h", 3600 * second}, {u"m", 60 * second}, {u"s", second}, {u"ms", second / 1000},
                                  {u"us", 1000},          {u"\u00B5s", 1000},    {u"\u03BCs", 1000},  {u"ns", 1}};

        QString limits(qint64 min, qint64 max) {
            return ValidationText::tr("Must be from %1 to %2.").arg(QString::number(min), QString::number(max));
        }

        bool looksWhole(QStringView text) {
            return allDigits(text.startsWith(u'-') ? text.sliced(1) : text);
        }

        std::optional<int> portOrZero(QStringView text) {
            bool ok = false;
            const int port = allDigits(text) ? text.toInt(&ok) : 0;
            return ok && port <= 65535 ? std::optional(port) : std::nullopt;
        }

        QString durationText(qint64 ns) {
            if (ns == 0) return u"0s"_s;
            QString text = ns < 0 ? u"-"_s : QString();
            for (const auto &unit : units) {
                if (unit.name == u"d" || (unit.nanoseconds == 1000 && unit.name != u"us")) continue;
                if (const auto count = ns / unit.nanoseconds) text += QString::number(qAbs(count)) + unit.name;
                ns %= unit.nanoseconds;
            }
            return text;
        }

        std::optional<QByteArray> fromBase64(const QString &text, bool urlAlphabet) {
            const auto alphabet = urlAlphabet ? QByteArray::Base64UrlEncoding : QByteArray::Base64Encoding;
            const auto bytes = QByteArray::fromBase64Encoding(text.toLatin1(), alphabet | QByteArray::AbortOnBase64DecodingErrors);
            return bytes ? std::optional(bytes.decoded) : std::nullopt;
        }
    }

    bool HasError(const Issues &issues) {
        return std::ranges::any_of(issues, [](const Issue &issue) { return issue.severity == Severity::Error; });
    }

    std::optional<qint64> ToInt(const QString &text) {
        const auto trimmed = text.trimmed();
        bool ok = false;
        const auto value = looksWhole(trimmed) ? trimmed.toLongLong(&ok) : 0;
        return ok ? std::optional(value) : std::nullopt;
    }

    QString Int(const QString &raw, qint64 min, qint64 max, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        if (!looksWhole(value.text)) return ValidationText::tr("Must be a whole number.");
        const auto number = ToInt(value.text);
        return number && *number >= min && *number <= max ? QString() : limits(min, max);
    }

    QString IntOrRange(const QString &raw, qint64 min, qint64 max, Empty empty, bool allowReversed) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        // A minus may belong to a number only where negative ones are allowed at all.
        static const QRegularExpression natural(uR"(\A([0-9]+)(?:-([0-9]+))?\z)"_s), any(uR"(\A(-?[0-9]+)(?:-(-?[0-9]+))?\z)"_s);
        const auto match = (min < 0 ? any : natural).match(value.text);
        if (!match.hasMatch()) return ValidationText::tr("Must be a whole number or a range like 10-20.");
        const auto first = ToInt(match.captured(1));
        const auto last = match.hasCaptured(2) ? ToInt(match.captured(2)) : first;
        for (const auto &number : {first, last}) {
            if (!number || *number < min || *number > max) return limits(min, max);
        }
        return *first <= *last || allowReversed ? QString() : ValidationText::tr("The range starts after it ends; put the smaller number first.");
    }

    QString Port(const QString &raw, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        return portOrZero(value.text).value_or(0) > 0 ? QString() : ValidationText::tr("Must be a port number from 1 to 65535.");
    }

    QString PortRange(const QString &raw, const PortRangeStyle &style) {
        const Value value(raw, Empty::Allowed);
        if (value.missing) return {};
        const bool colon = style.sep == RangeSep::Colon;
        const auto separator = colon ? u':' : u'-';
        const auto wrong = [&](QStringView part) {
            if (allDigits(part)) return ValidationText::tr("Ports must be at most 65535.");
            return colon ? ValidationText::tr("Use a range like 20000:30000.") : ValidationText::tr("Use a range like 20000-30000.");
        };
        const auto middle = value.text.indexOf(separator);
        if (middle < 0) {
            if (!portOrZero(value.text)) return wrong(value.text);
            if (style.allowSingle) return {};
            return (colon ? ValidationText::tr("\"%1\" is a single port; write it as %1:%1.") : ValidationText::tr("\"%1\" is a single port; write it as %1-%1.")).arg(value.text);
        }
        int ends[] = {0, 65535}; // what an open end means
        const QStringView parts[] = {QStringView(value.text).first(middle), QStringView(value.text).sliced(middle + 1)};
        for (int i = 0; i < 2; ++i) {
            if (parts[i].isEmpty() && style.allowOpenEnds) continue;
            const auto port = portOrZero(parts[i]);
            if (!port) return wrong(parts[i]);
            ends[i] = *port;
        }
        return ends[0] <= ends[1] || !style.checkOrder ? QString() : ValidationText::tr("The range starts after it ends, so it matches nothing.");
    }

    QString PortRangeOrder(const QString &text, const PortRangeStyle &style) {
        auto loose = style, strict = style;
        loose.checkOrder = false;
        strict.checkOrder = true;
        return PortRange(text, loose).isEmpty() ? PortRange(text, strict) : QString();
    }

    std::optional<qint64> ParseDurationNs(const QString &text) {
        auto rest = QStringView(text).trimmed();
        const bool negative = rest.startsWith(u'-');
        if (negative || rest.startsWith(u'+')) rest = rest.sliced(1);
        if (rest == u"0") return 0;
        if (rest.isEmpty()) return std::nullopt;

        // One more than the largest positive number: that is how far the negative ones go.
        constexpr quint64 most = quint64(1) << 63;
        static const QRegularExpression part(uR"(\G([0-9]*)(?:\.([0-9]*))?([^0-9.]+))"_s);
        quint64 total = 0;
        qsizetype at = 0;
        while (at < rest.size()) {
            const auto match = part.matchView(rest, at);
            if (!match.hasMatch() || (match.capturedLength(1) == 0 && match.capturedLength(2) == 0)) return std::nullopt;
            at = match.capturedEnd();
            const auto unit = std::ranges::find(units, match.capturedView(3), &Unit::name);
            if (unit == std::end(units)) return std::nullopt;
            const auto length = static_cast<quint64>(unit->nanoseconds);
            bool ok = true;
            const auto whole = match.capturedLength(1) == 0 ? 0 : match.capturedView(1).toULongLong(&ok);
            if (!ok || whole > most / length) return std::nullopt;
            // More digits than these are far below a nanosecond.
            const auto digits = match.capturedView(2).first(qMin<qsizetype>(match.capturedLength(2), 18));
            const auto fraction = static_cast<quint64>(digits.toDouble() * (static_cast<double>(length) / std::pow(10.0, digits.size())));
            const auto sum = whole * length + fraction;
            if (sum > most || total > most - sum) return std::nullopt;
            total += sum;
        }
        if (negative) return static_cast<qint64>(0 - total);
        return total < most ? std::optional(static_cast<qint64>(total)) : std::nullopt;
    }

    QString Duration(const QString &raw, const DurationRule &rule) {
        const Value value(raw, rule.empty);
        if (value.missing) return value.answer;
        const auto ns = ParseDurationNs(value.text);
        if (!ns) {
            static const QRegularExpression number(uR"(\A[0-9]+(\.[0-9]+)?\z)"_s);
            return number.match(value.text).hasMatch()
                       ? ValidationText::tr("Add a unit: write %1ms or %1s, not %1.").arg(value.text)
                       : ValidationText::tr("Not a duration. Use a number followed by a unit (ns, us, ms, s, m, h or d), for example 500ms or 1m30s.");
        }
        if (*ns < 0 && !rule.allowNegative) return ValidationText::tr("Must not be negative.");
        if (rule.wholeSeconds && *ns % second != 0) return ValidationText::tr("Use whole seconds, for example 30s.");
        if (rule.minNs && *ns < *rule.minNs) return ValidationText::tr("Must be at least %1.").arg(durationText(*rule.minNs));
        if (rule.maxNs && *ns > *rule.maxNs) return ValidationText::tr("Must be at most %1.").arg(durationText(*rule.maxNs));
        return {};
    }

    QString MemoryBytes(const QString &raw, bool allowBareInteger, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        static const QRegularExpression size(uR"(\A([0-9]*)\s*(.*)\z)"_s, QRegularExpression::DotMatchesEverythingOption),
            negative(uR"(\A-[0-9])"_s), fraction(uR"(\A[0-9]*[.,][0-9])"_s);
        if (negative.match(value.text).hasMatch()) return ValidationText::tr("Must not be negative.");
        if (fraction.match(value.text).hasMatch() && !value.text.startsWith(u',')) return ValidationText::tr("Use a whole number before the unit.");
        const auto match = size.match(value.text);
        const auto digits = match.captured(1), unit = match.captured(2), name = unit.toLower();
        if (digits.isEmpty()) return ValidationText::tr("Not a size. Use a whole number followed by a unit, for example 8m or 512kb.");
        const auto tooLarge = [] { return ValidationText::tr("The number is too large."); };
        bool ok = false;
        if (unit.isEmpty()) {
            if (!allowBareInteger) return ValidationText::tr("Add a unit, for example 8m or 512kb.");
            digits.toLongLong(&ok);
            return ok ? QString() : tooLarge();
        }
        const auto count = digits.toULongLong(&ok);
        if (!ok) return tooLarge();
        // Each is 1024 of the one before; all but the first also with a "b".
        const auto power = u"bkmgtpe"_s.indexOf(name[0]);
        if (power < 0 || (name.size() > 1 && (power == 0 || name.sliced(1) != u"b"))) {
            return ValidationText::tr("Unknown unit \"%1\". Use b, k, kb, m, mb, g or gb.").arg(shortened(unit));
        }
        return count <= std::numeric_limits<quint64>::max() >> (10 * power) ? QString() : tooLarge();
    }

    QString Required(const QString &raw) {
        return Value(raw, Empty::Required).answer;
    }

    QString OneOf(const QString &raw, const QStringList &allowed, Empty empty, Qt::CaseSensitivity cs) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        if (allowed.contains(value.text, cs)) return {};
        constexpr qsizetype most = 12;
        QStringList shown = allowed;
        shown.removeAll(QString());
        if (shown.size() > most) shown = shown.first(most) << QString(QChar(0x2026));
        return ValidationText::tr("Unknown value \"%1\". Use one of: %2.").arg(shortened(value.text), shown.join(u", "_s));
    }

    QString Base64(const QString &raw, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        const auto bytes = fromBase64(value.text, false);
        // One character more than whole groups cannot carry a byte, and Qt does not mind it.
        return bytes && !bytes->isEmpty() && value.text.size() % 4 != 1 ? QString() : ValidationText::tr("Not valid base64.");
    }

    QString Base64Key(const QString &raw, int bytes, bool urlAlphabet, bool padded, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        const int characters = (bytes * 8 + 5) / 6, padding = padded ? (4 - characters % 4) % 4 : 0;
        const auto decoded = fromBase64(value.text, urlAlphabet);
        if (decoded && decoded->size() == bytes && value.text.size() == characters + padding && value.text.count(u'=') == padding) return {};
        const auto message = urlAlphabet ? padded ? ValidationText::tr("Must be a %1-byte key in URL-safe base64 (%2 characters).")
                                                  : ValidationText::tr("Must be a %1-byte key in URL-safe base64 without padding (%2 characters).")
                             : padded    ? ValidationText::tr("Must be a %1-byte key in base64 (%2 characters).")
                                         : ValidationText::tr("Must be a %1-byte key in base64 without padding (%2 characters).");
        return message.arg(QString::number(bytes), QString::number(characters + padding));
    }

    QString Hex(const QString &raw, int minChars, int maxChars, bool evenLength, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        const auto size = value.text.size();
        if (std::ranges::any_of(value.text, [](QChar c) { return hexValue(c.unicode()) < 0; })) return ValidationText::tr("Must be hexadecimal (0-9, a-f).");
        if (evenLength && size % 2 != 0) return ValidationText::tr("Must have an even number of characters.");
        if (maxChars > 0 && size > maxChars) return ValidationText::tr("Must be at most %1 characters long.").arg(maxChars);
        if (size < minChars) return ValidationText::tr("Must be at least %1 characters long.").arg(minChars);
        return {};
    }

    QString Uuid(const QString &raw, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        static const QRegularExpression uuid(
            uR"(\A(?:(?<id>[[:xdigit:]]{32}|[[:xdigit:]]{8}(?:-[[:xdigit:]]{4}){3}-[[:xdigit:]]{12})|\{(?&id)\}|urn:uuid:(?&id))\z)"_s);
        return uuid.match(value.text).hasMatch() ? QString() : ValidationText::tr("Must be a UUID, for example 123e4567-e89b-12d3-a456-426614174000.");
    }

    QString XrayId(const QString &raw, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        // By its length in bytes Xray takes a text for a UUID or makes one of it. It does not look beyond the last digit it needs.
        static const QRegularExpression uuid(uR"(\A-?[[:xdigit:]]{8}(?:-?[[:xdigit:]]{4}){3}-?[[:xdigit:]]{12})"_s);
        const auto size = value.text.toUtf8().size();
        const bool good = size <= 30 || (size >= 32 && size <= 36 && uuid.match(value.text).hasMatch());
        return good ? QString() : ValidationText::tr("Must be a UUID, or a custom ID of at most 30 bytes.");
    }

    QString HttpToken(const QString &raw, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        const bool good = std::ranges::all_of(value.text, [](QChar c) { return isLetterOrDigit(c.unicode()) || u"!#$%&'*+-.^_`|~"_s.contains(c); });
        return good ? QString() : ValidationText::tr("Must not contain spaces or special characters.");
    }

    QString JsonObject(const QString &raw, Empty empty) {
        const Value value(raw, empty);
        if (value.missing) return value.answer;
        QJsonParseError error;
        const auto bytes = raw.toUtf8(); // with the spaces, or the place of an error would be wrong
        const auto document = QJsonDocument::fromJson(bytes, &error);
        if (error.error == QJsonParseError::NoError) return document.isObject() ? QString() : ValidationText::tr("Must be a JSON object.");
        const auto before = QString::fromUtf8(bytes.first(qBound(0, error.offset, static_cast<int>(bytes.size()))));
        return ValidationText::tr("Not valid JSON: %1 (line %2, column %3).")
            .arg(error.errorString(), QString::number(before.count(u'\n') + 1), QString::number(before.size() - before.lastIndexOf(u'\n')));
    }

    QString Regex(const QString &raw) {
        const QRegularExpression pattern(raw.trimmed());
        return pattern.isValid() ? QString() : ValidationText::tr("Invalid regular expression: %1.").arg(pattern.errorString());
    }

    QStringList Items(const QString &text, Split split) {
        const auto separator = [split](QChar c) {
            switch (split) {
                case Split::Comma: return c == u',';
                case Split::Newline: return c == u'\n';
                case Split::CommaOrNewline: return c == u',' || c == u'\n';
                case Split::Whitespace: return c.isSpace();
            }
            return false;
        };
        QStringList items;
        for (auto at = text.cbegin(); at != text.cend();) {
            const auto end = std::find_if(at, text.cend(), separator);
            if (const auto item = QStringView(at, end).trimmed(); !item.isEmpty()) items << item.toString();
            at = end == text.cend() ? end : end + 1;
        }
        return items;
    }

    QString EachItem(const QString &text, Split split, const Rule &item, Empty empty, bool echoItem) {
        const auto items = Items(text, split);
        if (items.isEmpty()) return Value(QString(), empty).answer;
        for (qsizetype i = 0; item && i < items.size(); ++i) {
            const auto message = item(items[i]);
            if (message.isEmpty()) continue;
            const auto number = QString::number(i + 1);
            return echoItem ? ValidationText::tr("Item %1 (\"%2\"): %3").arg(number, shortened(items[i]), message) : ValidationText::tr("Item %1: %2").arg(number, message);
        }
        return {};
    }

    Rule Rules::AllOf(const QList<Rule> &rules) {
        return [rules](const QString &text) {
            QString message;
            for (qsizetype i = 0; i < rules.size() && message.isEmpty(); ++i) {
                if (rules[i]) message = rules[i](text);
            }
            return message;
        };
    }
}
