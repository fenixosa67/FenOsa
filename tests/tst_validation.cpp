// FenOsa · 2026-12-23 · GPL-3.0
#include "include/validation/Validation.h"

#include <QTest>

using namespace Validation;
using namespace Qt::StringLiterals;

namespace {
    using Check = std::function<QString(const QString &)>;

    void accepts(const Check &check, const QStringList &values) {
        for (const auto &value : values) {
            const auto message = check(value);
            QVERIFY2(message.isEmpty(), qPrintable(u"\"%1\" is refused: %2"_s.arg(value, message)));
        }
    }

    void refuses(const Check &check, const QStringList &values, const QString &part = {}) {
        for (const auto &value : values) {
            const auto message = check(value);
            QVERIFY2(!message.isEmpty(), qPrintable(u"\"%1\" is accepted"_s.arg(value)));
            QVERIFY2(message.contains(part), qPrintable(u"\"%1\": %2"_s.arg(value, message)));
        }
    }
}

class TestValidation : public QObject {
    Q_OBJECT

private slots:
    void emptyValues() {
        const auto required = u"This field is required."_s;
        QCOMPARE(Required(u"  "_s), required);
        QCOMPARE(Port({}), required);
        QCOMPARE(Port(u" "_s, Empty::Allowed), QString());
        QCOMPARE(Int({}, 0, 1), QString());
        QCOMPARE(EachItem(u" , "_s, Split::Comma, Rules::Ip(), Empty::Required), required);
        QCOMPARE(EachItem({}, Split::Comma, Rules::Ip()), QString());
    }

    void numbers() {
        QCOMPARE(ToInt(u" -9223372036854775808 "_s), std::numeric_limits<qint64>::min());
        QCOMPARE(ToInt(u"007"_s), 7);
        for (const auto &bad : {u"9223372036854775808"_s, u"+1"_s, u"--1"_s, u"-"_s, u"1.5"_s, u"\u0663"_s, QString()}) QVERIFY(!ToInt(bad));
        const Check percent = Rules::Int(0, 100);
        accepts(percent, {u"0"_s, u"100"_s, u" 5 "_s});
        refuses(percent, {u"101"_s, u"-1"_s, u"99999999999999999999"_s}, u"from 0 to 100"_s);
        refuses(percent, {u"a"_s, u"1 2"_s}, u"whole number"_s);
        accepts(Rules::Port(), {u"1"_s, u"65535"_s, u"00443"_s});
        refuses(Rules::Port(), {u"0"_s, u"65536"_s, u"-1"_s, u"http"_s});
    }

    void ranges() {
        const Check natural = [](const QString &text) { return IntOrRange(text, 0, 100); };
        accepts(natural, {u"5"_s, u"1-2"_s, u"2-2"_s});
        refuses(natural, {u"2-1"_s}, u"starts after it ends"_s);
        refuses(natural, {u"5-101"_s}, u"from 0 to 100"_s);
        refuses(natural, {u"1-"_s, u"-3"_s, u"1-2-3"_s, u"1 - 2"_s}, u"a range like"_s);
        accepts([](const QString &text) { return IntOrRange(text, -9, 50, Empty::Allowed, true); }, {u"-3--5"_s, u"-3-4"_s, u"9-1"_s});

        accepts([](const QString &text) { return PortRange(text); }, {u"1:2"_s, u"0:65535"_s});
        refuses([](const QString &text) { return PortRange(text); }, {u"5"_s}, u"write it as 5:5"_s);
        refuses([](const QString &text) { return PortRange(text); }, {u"1-2"_s, u":2"_s, u"1:"_s, u"a:1"_s, u"1:2:3"_s}, u"20000:30000"_s);
        refuses([](const QString &text) { return PortRange(text); }, {u"1:65536"_s}, u"at most 65535"_s);
        const PortRangeStyle open{RangeSep::Dash, true, true, true};
        accepts([&](const QString &text) { return PortRange(text, open); }, {u"-5"_s, u"5-"_s, u"-"_s, u"7"_s});
        // sing-box takes a reversed range, so that is only a warning.
        const PortRangeStyle loose{.checkOrder = false};
        QCOMPARE(PortRange(u"2:1"_s, loose), QString());
        QVERIFY(PortRangeOrder(u"2:1"_s, loose).contains(u"matches nothing"_s));
        QCOMPARE(PortRangeOrder(u"1:2"_s, loose), QString());
        QCOMPARE(PortRangeOrder(u"x"_s, loose), QString());
    }

    void durations() {
        constexpr qint64 second = 1'000'000'000;
        const QList<std::pair<QString, qint64>> good = {
            {u"1h30m"_s, 5400 * second}, {u".5s"_s, second / 2}, {u"1.s"_s, second}, {u"-10ms"_s, -second / 100}, {u"0"_s, 0}, {u"1d"_s, 86400 * second},
            {u"1\u00B5s"_s, 1000}, {u"1\u03BCs"_s, 1000}, {u"1us2ns"_s, 1002}, {u"1.9999999999999999999s"_s, 2 * second - 1},
            {u"2562047h47m16.854775807s"_s, std::numeric_limits<qint64>::max()}, {u"-2562047h47m16.854775808s"_s, std::numeric_limits<qint64>::min()}};
        for (const auto &[text, ns] : good) {
            const auto read = ParseDurationNs(text);
            QVERIFY2(read, qPrintable(text));
            QVERIFY2(qAbs(*read - ns) <= 1, qPrintable(u"%1: %2"_s.arg(text).arg(*read)));
        }
        for (const auto &bad : {u"5"_s, u"s"_s, u".s"_s, u"1x"_s, u"1 s"_s, u"1..5s"_s, u"-"_s, u"2562047h47m16.854775808s"_s, u"106752d"_s,
                                u"9223372036854775808ns9223372036854775808ns"_s}) {
            QVERIFY2(!ParseDurationNs(bad), qPrintable(bad));
        }
        refuses(Rules::Duration(), {u"5"_s}, u"write 5ms or 5s"_s);
        refuses(Rules::Duration(), {u"-5s"_s}, u"negative"_s);
        refuses(Rules::Duration({.wholeSeconds = true}), {u"1500ms"_s}, u"whole seconds"_s);
        refuses(Rules::Duration({.minNs = 3 * second / 2, .maxNs = 90 * second}), {u"1s"_s}, u"at least 1s500ms"_s);
        refuses(Rules::Duration({.minNs = 3 * second / 2, .maxNs = 90 * second}), {u"2m"_s}, u"at most 1m30s"_s);
    }

    void memory() {
        accepts(Rules::MemoryBytes(true), {u"8"_s, u"8m"_s, u"512 KB"_s, u"0b"_s, u"15e"_s, u"17179869183g"_s});
        refuses(Rules::MemoryBytes(false), {u"8"_s}, u"Add a unit"_s);
        refuses(Rules::MemoryBytes(true), {u"16e"_s, u"17179869184g"_s, u"99999999999999999999"_s}, u"too large"_s);
        refuses(Rules::MemoryBytes(true), {u"8x"_s, u"8bb"_s, u"8m m"_s}, u"Unknown unit"_s);
        refuses(Rules::MemoryBytes(true), {u"1.5m"_s}, u"whole number"_s);
        refuses(Rules::MemoryBytes(true), {u"-1m"_s}, u"negative"_s);
        refuses(Rules::MemoryBytes(true), {u"m"_s}, u"Not a size"_s);
    }

    void addresses() {
        accepts(Rules::Ip(), {u"1.2.3.4"_s, u"::"_s, u"::1"_s, u"1:2:3:4:5:6:7::"_s, u"::ffff:1.2.3.4"_s, u"1:2:3:4:5:6:1.2.3.4"_s, u"ABCD::"_s});
        refuses(Rules::Ip(), {u"01.2.3.4"_s, u"1.2.3"_s, u"1.2.3.256"_s, u":::"_s, u"1::2::3"_s, u"1:2:3:4:5:6:7:8:9"_s, u"1:2:3:4::5:6:7:8"_s,
                              u"12345::"_s, u"1.2.3.4::"_s, u"::1.2.3.04"_s, u"[::1]"_s, u"::1:"_s, u"1.2.3.4%a"_s, u"::1%"_s}, u"Not a valid IP address"_s);
        refuses(Rules::Ip(), {u"fe80::1%eth0"_s}, u"zone"_s);
        refuses(Rules::Ip(Family::V4), {u"::1"_s}, u"IPv4"_s);
        refuses(Rules::Ip(Family::V6), {u"1.2.3.4"_s}, u"IPv6"_s);

        accepts(Rules::Cidr(), {u"10.0.0.0/8"_s, u"::/0"_s, u"fd00::/128"_s, u"0.0.0.0/32"_s});
        accepts(Rules::Cidr(Family::Any, true), {u"10.0.0.1"_s});
        refuses(Rules::Cidr(), {u"10.0.0.1"_s, u"10.0.0.0/"_s, u"10.0.0.0/+8"_s}, u"with a prefix length"_s);
        refuses(Rules::Cidr(), {u"10.0.0.0/33"_s}, u"from 0 to 32"_s);
        refuses(Rules::Cidr(), {u"::/129"_s}, u"from 0 to 128"_s);
        refuses(Rules::Cidr(), {u"10.0.0.0/08"_s}, u"leading zeros"_s);
        refuses(Rules::Cidr(), {u"10.0.0.0/255.0.0.0"_s}, u"netmask"_s);
    }

    void hosts() {
        const QString longest = QStringList(5, QString(49, u'a')).join(u'.');
        accepts(Rules::Host(), {u"example.com"_s, u"example.com."_s, u"a_b.c"_s, u"1.2.3.4"_s, u"::1"_s, u"[::1]"_s, u"fe80::1%eth0"_s,
                                u"\u043F\u0440\u0438\u043C\u0435\u0440.\u0440\u0444"_s, QString(63, u'a'), longest + u".abc"_s});
        refuses(Rules::Host(), {u"example..com"_s, u".com"_s, u"-a.com"_s, u"a-.com"_s, u"a*b"_s, u"[a]"_s, u"[1.2.3.4]"_s, u"[::1"_s, u"[::1]]"_s,
                                QString(64, u'a'), longest + u".abcd"_s}, u"Not a valid host name"_s);
        refuses(Rules::Host(), {u"1.2.3"_s, u"256.1.1.1"_s, u"999"_s}, u"IPv4"_s); // the core would look for such a name
        refuses(Rules::Host(), {u"1:2:3"_s, u":::"_s}, u"IPv6"_s);
        refuses(Rules::Host(), {u"example.com:80"_s, u"1.2.3.4:80"_s, u"[::1]:80"_s}, u"in its own field"_s);
        refuses(Rules::Host(), {u"https://a.b"_s}, u"without a scheme"_s);
        refuses(Rules::Host(), {u"a/b"_s, u"u@a"_s}, u"without a path"_s);
        refuses(Rules::Host(), {u"a b"_s}, u"spaces"_s);

        accepts(Rules::HostPort(true), {u"example.com:443"_s, u"1.2.3.4:1"_s, u"[::1]:443"_s});
        accepts(Rules::HostPort(false), {u"example.com"_s, u"::1"_s, u"[::1]"_s});
        refuses(Rules::HostPort(true), {u"example.com"_s, u"[::1]"_s}, u"Add the port"_s);
        refuses(Rules::HostPort(true), {u"::1"_s, u"2001:db8::1:443"_s}, u"in brackets"_s);
        refuses(Rules::HostPort(true), {u"a:0"_s, u"a:"_s, u"a: 443"_s, u"a:65536"_s, u"[::1]:x"_s}, u"port number"_s);
        refuses(Rules::HostPort(false), {u":80"_s, u"a..b:80"_s, u"[a]:80"_s, u"[fe80::1%a]]:80"_s});
    }

    void urls() {
        const auto web = Rules::Url({u"http"_s, u"https"_s});
        accepts(web, {u"http://a"_s, u"HTTPS://a.b:443/c?d#e"_s, u"https://u:p@a/"_s, u"http://[::1]:80/"_s, u"https://a/:99999"_s, u"https://a:9@b"_s});
        refuses(web, {u"ftp://a"_s, u"a.b"_s, u"//a"_s}, u"starting with http:// or https://"_s);
        refuses(web, {u"http://a:0"_s, u"http://a:70000"_s, u"http://a:b"_s, u"http://u:p@a:b/"_s}, u"port number"_s);
        refuses(web, {u"http://"_s, u"http:///a"_s, u"http:a"_s}, u"Not a valid URL"_s);
        refuses(web, {u"http://a b"_s}, u"spaces"_s);
        accepts(Rules::Url({}), {u"any://a"_s});
        refuses(Rules::Url({u"a"_s, u"b"_s, u"c"_s}), {u"d://a"_s}, u"a://, b:// or c://"_s);
    }

    void keys() {
        const QString body(42, u'A');
        accepts(Rules::Base64Key(32), {body + u"A="_s, body + u"/="_s, body + u"B="_s}); // the spare bits of the last character do not matter
        refuses(Rules::Base64Key(32), {body + u"A"_s, body + u"A=="_s, body + u"_="_s, body, u"!"_s}, u"32-byte key in base64 (44 characters)"_s);
        accepts(Rules::Base64Key(32, true, false), {body + u"_"_s});
        refuses(Rules::Base64Key(32, true, false), {body + u"_="_s, body + u"/"_s}, u"URL-safe base64 without padding (43"_s);
        accepts([](const QString &text) { return Base64(text); }, {u"YQ=="_s, u"YQ"_s, u"abcd"_s});
        refuses([](const QString &text) { return Base64(text); }, {u"a"_s, u"abcde"_s, u"ab-_"_s, u"="_s, u"ab c"_s});

        const Check shortId = [](const QString &text) { return Hex(text, 0, 16); };
        accepts(shortId, {QString(), u"0a"_s, u"0123456789ABCDEF"_s});
        refuses(shortId, {u"abc"_s}, u"even number"_s);
        refuses(shortId, {u"0123456789abcdef01"_s}, u"at most 16"_s);
        refuses(shortId, {u"0x12"_s, u"\uFF41\uFF42"_s}, u"hexadecimal"_s);

        const auto uuid = u"123e4567-e89b-12d3-a456-426614174000"_s, bare = QString(uuid).remove(u'-');
        accepts(Rules::Uuid(), {uuid, uuid.toUpper(), bare, u"{%1}"_s.arg(uuid), u"urn:uuid:"_s + bare});
        refuses(Rules::Uuid(), {u"{%1"_s.arg(uuid), u"URN:UUID:"_s + uuid, uuid.chopped(1), u"my name"_s, uuid + u'0'});
        accepts(Rules::XrayId(), {uuid, bare, u"my name"_s, QString(15, QChar(0x044F))});
        refuses(Rules::XrayId(), {QString(31, u'a'), QString(16, QChar(0x044F)), QString(36, u'g'), uuid + u'0'});
    }

    void otherText() {
        accepts(Rules::HttpToken(), {u"X-Name_1"_s, u"!#$%&'*+-.^_`|~"_s});
        refuses(Rules::HttpToken(), {u"Host:"_s, u"a b"_s, u"\u00E9"_s});
        accepts(Rules::JsonObject(), {u"{}"_s, u" {\"a\": [1]} "_s});
        refuses(Rules::JsonObject(), {u"[]"_s}, u"a JSON object"_s);
        refuses(Rules::JsonObject(), {u"\n\n{\"a\" 1}"_s}, u"line 3, column"_s);
        accepts(Rules::OneOf({u"a"_s, QString(), u"B"_s}, Empty::Allowed, Qt::CaseInsensitive), {u"A"_s, u"b"_s});
        refuses(Rules::OneOf({u"a"_s, QString(), u"b"_s}), {u"A"_s}, u"one of: a, b."_s);
        accepts(Rules::Regex(), {u"(?<=a)b"_s});
        refuses(Rules::Regex(), {u"("_s}, u"Invalid regular expression"_s);
    }

    void lists() {
        QCOMPARE(Items(u" a, b\n\n c ,,"_s, Split::CommaOrNewline), (QStringList{u"a"_s, u"b"_s, u"c"_s}));
        QCOMPARE(Items(u"a b\tc\n"_s, Split::Whitespace), (QStringList{u"a"_s, u"b"_s, u"c"_s}));
        QCOMPARE(Items(u"a, b"_s, Split::Newline), QStringList{u"a, b"_s});
        QCOMPARE(EachItem(u"1.1.1.1, x"_s, Split::Comma, Rules::Ip()), u"Item 2 (\"x\"): Not a valid IP address."_s);
        QCOMPARE(EachItem(u"secret"_s, Split::Comma, Rules::Ip(), Empty::Allowed, false), u"Item 1: Not a valid IP address."_s);
        const auto both = Rules::AllOf({Rules::Host(), Rule(), Rules::Ip()});
        QCOMPARE(both(u"1.1.1.1"_s), QString());
        QVERIFY(both(u"a b"_s).contains(u"spaces"_s));
        QVERIFY(both(u"a.b"_s).contains(u"IP address"_s));
        QVERIFY(!HasError({{Severity::Warning, {}, {}, {}}}));
        QVERIFY(HasError({{Severity::Warning, {}, {}, {}}, {Severity::Error, {}, {}, {}}}));
    }

    // Each of these was put to Go's regexp.Compile as well.
    void goPatterns() {
        accepts(&GoRegex, {u"^(.+\\.)?example\\.com$"_s, u"a*?"_s, u"^*"_s, u"(|a)*"_s, u"()*"_s, u"a{1000}"_s, u"(a{10}){100}"_s, u"((a{10}){0}){1000}"_s,
                           u"a{,5}"_s, u"a{02}"_s, u"{"_s, u"a{2"_s, u"a*(?i)*"_s, u"(?i-s:a)"_s, u"(?P<n>a)"_s, u"(?<n>a)"_s, u"\\12"_s, u"\\x{10FFFF}"_s,
                           u"\\Qa**\\E"_s, u"\\Q"_s, u"\\Qa\\E*"_s, u"\\pL"_s, u"\\p{Greek}"_s, u"\\p{^gr_eek}"_s, u"\\P{Letter}"_s, u"[]a]"_s, u"[^]a]"_s,
                           u"[a-]"_s, u"[\\d-z]"_s, u"[[:^alpha:]]"_s, u"[[:a]"_s, u"a||b"_s, u"\\z"_s, u"[\U0001F600-\U0001F642]"_s});
        refuses(&GoRegex, {u"(?=a)"_s, u"(?!a)"_s, u"(?<=a)b"_s, u"(?>a)"_s, u"(?#a)"_s, u"(\\w)\\1"_s, u"a*+"_s, u"\\Z"_s, u"\\h"_s, u"\\C"_s, u"\\p{Alphabetic}"_s,
                           u"\\p{Grek}"_s, u"[[:foo:]]"_s, u"\\x{110000}"_s, u"(?P<a-b>c)"_s, u"(?--i)"_s, u"[\\b]"_s}, u"does not support"_s);
        refuses(&GoRegex, {u"a{1001}"_s, u"(a{10}){101}"_s, u"(x{500,}){3}"_s, u"(a|b{600}){2}"_s}, u"at most 1000 repetitions"_s);
        refuses(&GoRegex, {u"*"_s, u"(*)"_s, u"a|*"_s, u"(?i)*"_s, u"a{5,3}"_s, u"("_s, u")"_s, u"["_s, u"[]"_s, u"[z-a]"_s, u"\\"_s, u"\\Q)\\E)"_s, u"(?i"_s});
    }
};

QTEST_APPLESS_MAIN(TestValidation)
#include "tst_validation.moc"
