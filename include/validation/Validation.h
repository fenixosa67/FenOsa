// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>
#include <utility>

// Checks of values that the user types or a subscription brings.
//
// A check returns an empty string for a good value and otherwise one sentence for the user, without the name of the field. What is good is
// decided by the cores' own parsers, so a value that passes here does not stop the core from starting. Spaces around a value do not count,
// but the cores do not trim: store the trimmed text. Everything here may be called on any thread.
namespace Validation {
    enum class Severity { Error, Warning };

    struct Issue {
        Severity severity = Severity::Error;
        QString field;
        QString message;
        QString value; // shown next to the message, so never a password, a key or a UUID
    };
    using Issues = QList<Issue>;
    bool HasError(const Issues &issues);

    enum class Empty { Allowed, Required };
    enum class Family { Any, V4, V6 };
    enum class RangeSep { Colon, Dash };
    enum class Split { Comma, Newline, CommaOrNewline, Whitespace };
    using Rule = std::function<QString(const QString &text)>;

    // --- Numbers ---

    // ASCII digits with an optional minus; nothing when it does not fit.
    std::optional<qint64> ToInt(const QString &text);
    QString Int(const QString &text, qint64 min, qint64 max, Empty empty = Empty::Allowed);
    // "n" or "a-b".
    QString IntOrRange(const QString &text, qint64 min, qint64 max, Empty empty = Empty::Allowed, bool allowReversed = false);
    QString Port(const QString &text, Empty empty = Empty::Required);

    // sing-box writes ranges with a colon and takes a reversed one, which matches nothing: turn checkOrder off there and warn with PortRangeOrder.
    struct PortRangeStyle {
        RangeSep sep = RangeSep::Colon;
        bool allowSingle = false;
        bool allowOpenEnds = false; // ":2000", "1000:"
        bool checkOrder = true;
    };
    QString PortRange(const QString &text, const PortRangeStyle &style = {});
    QString PortRangeOrder(const QString &text, const PortRangeStyle &style = {}); // only about the order

    // "1h30m", "0.5s", "-10ms"; also days. In nanoseconds.
    std::optional<qint64> ParseDurationNs(const QString &text);
    struct DurationRule {
        Empty empty = Empty::Allowed;
        bool allowNegative = false;
        bool wholeSeconds = false;
        std::optional<qint64> minNs = {}, maxNs = {};
    };
    QString Duration(const QString &text, const DurationRule &rule = {});

    // "8m", "512 KB". Without a unit only where the core gets a JSON number.
    QString MemoryBytes(const QString &text, bool allowBareInteger, Empty empty = Empty::Allowed);

    // --- Addresses ---

    QString Ip(const QString &text, Family family = Family::Any, Empty empty = Empty::Required);
    QString Cidr(const QString &text, Family family = Family::Any, bool allowBareIp = false, Empty empty = Empty::Required);
    QString Host(const QString &text, Empty empty = Empty::Required); // a name or an address, also "[::1]"
    QString HostPort(const QString &text, bool portRequired, Empty empty = Empty::Required);
    QString Url(const QString &text, const QStringList &schemes, Empty empty = Empty::Allowed); // no schemes: any

    // --- Keys and other text ---

    QString Required(const QString &text);
    QString OneOf(const QString &text, const QStringList &allowed, Empty empty = Empty::Allowed, Qt::CaseSensitivity cs = Qt::CaseSensitive);
    QString Base64(const QString &text, Empty empty = Empty::Allowed);
    QString Base64Key(const QString &text, int bytes, bool urlAlphabet = false, bool padded = true, Empty empty = Empty::Required);
    QString Hex(const QString &text, int minChars, int maxChars, bool evenLength = true, Empty empty = Empty::Allowed); // 0: no limit
    QString Uuid(const QString &text, Empty empty = Empty::Required);   // as sing-box reads it
    QString XrayId(const QString &text, Empty empty = Empty::Required); // Xray also makes a UUID from a short text
    QString HttpToken(const QString &text, Empty empty = Empty::Allowed);
    QString JsonObject(const QString &text, Empty empty = Empty::Allowed);
    QString Regex(const QString &pattern);   // for the program itself
    QString GoRegex(const QString &pattern); // for the core

    // --- Lists ---

    QStringList Items(const QString &text, Split split);
    // About the first bad item. `echoItem`: repeat it in the message; not for secrets.
    QString EachItem(const QString &text, Split split, const Rule &item, Empty empty = Empty::Allowed, bool echoItem = true);

    // The checks above with everything but the text settled.
    namespace Rules {
        template <auto check, class... Settings>
        Rule Settled(Settings... settings) {
            return [settings...](const QString &text) { return check(text, settings...); };
        }

        inline Rule Required() { return Settled<&Validation::Required>(); }
        inline Rule Regex() { return Settled<&Validation::Regex>(); }
        inline Rule Int(qint64 min, qint64 max, Empty empty = Empty::Allowed) { return Settled<&Validation::Int>(min, max, empty); }
        inline Rule Port(Empty empty = Empty::Required) { return Settled<&Validation::Port>(empty); }
        inline Rule Duration(const DurationRule &rule = {}) { return Settled<&Validation::Duration>(rule); }
        inline Rule MemoryBytes(bool bare, Empty empty = Empty::Allowed) { return Settled<&Validation::MemoryBytes>(bare, empty); }
        inline Rule Ip(Family family = Family::Any, Empty empty = Empty::Required) { return Settled<&Validation::Ip>(family, empty); }
        inline Rule Cidr(Family family = Family::Any, bool allowBareIp = false, Empty empty = Empty::Required) {
            return Settled<&Validation::Cidr>(family, allowBareIp, empty);
        }
        inline Rule Host(Empty empty = Empty::Required) { return Settled<&Validation::Host>(empty); }
        inline Rule HostPort(bool portRequired, Empty empty = Empty::Required) { return Settled<&Validation::HostPort>(portRequired, empty); }
        inline Rule Url(const QStringList &schemes, Empty empty = Empty::Allowed) { return Settled<&Validation::Url>(schemes, empty); }
        inline Rule OneOf(const QStringList &allowed, Empty empty = Empty::Allowed, Qt::CaseSensitivity cs = Qt::CaseSensitive) {
            return Settled<&Validation::OneOf>(allowed, empty, cs);
        }
        inline Rule Base64Key(int bytes, bool urlAlphabet = false, bool padded = true, Empty empty = Empty::Required) {
            return Settled<&Validation::Base64Key>(bytes, urlAlphabet, padded, empty);
        }
        inline Rule Uuid(Empty empty = Empty::Required) { return Settled<&Validation::Uuid>(empty); }
        inline Rule XrayId(Empty empty = Empty::Required) { return Settled<&Validation::XrayId>(empty); }
        inline Rule HttpToken(Empty empty = Empty::Allowed) { return Settled<&Validation::HttpToken>(empty); }
        inline Rule JsonObject(Empty empty = Empty::Allowed) { return Settled<&Validation::JsonObject>(empty); }
        inline Rule List(Split split, const Rule &item, Empty empty = Empty::Allowed, bool echoItem = true) {
            return Settled<&Validation::EachItem>(split, item, empty, echoItem);
        }
        Rule AllOf(const QList<Rule> &rules); // the first complaint
    }
}
