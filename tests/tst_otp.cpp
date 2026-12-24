// FenOsa · 2026-12-23 · GPL-3.0
// One-time codes: the numbers of RFC 4226 and RFC 6238, and what can be brought in from other apps. All secrets are the RFCs' own or made up.
#include <QtTest>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>

#include "include/otp/Otp.h"

using namespace Qt::StringLiterals;

class TestOtp : public QObject {
    Q_OBJECT

    static OTP::Entry entry(const QByteArray &key, OTP::Type type = OTP::Type::TOTP, OTP::Algorithm algorithm = OTP::Algorithm::SHA1, int digits = 8) {
        OTP::Entry e;
        e.name = u"me@example.test"_s;
        e.issuer = u"Example"_s;
        e.secret = OTP::Base32Encode(key);
        e.type = type;
        e.algorithm = algorithm;
        e.digits = digits;
        return e;
    }

    static void same(const OTP::Entry &a, const OTP::Entry &b) {
        QCOMPARE(a.name, b.name);
        QCOMPARE(a.issuer, b.issuer);
        QCOMPARE(a.secret, b.secret);
        QCOMPARE(a.type, b.type);
        QCOMPARE(a.algorithm, b.algorithm);
        QCOMPARE(a.digits, b.digits);
        QCOMPARE(a.period, b.period);
        QCOMPARE(a.counter, b.counter);
    }

private slots:
    void base32() {
        // RFC 4648, without the padding.
        const QList<std::pair<QByteArray, QString>> pairs = {{"", u""_s}, {"f", u"MY"_s}, {"fo", u"MZXQ"_s}, {"foo", u"MZXW6"_s},
                                                             {"foob", u"MZXW6YQ"_s}, {"fooba", u"MZXW6YTB"_s}, {"foobar", u"MZXW6YTBOI"_s}};
        for (const auto &[bytes, text] : pairs) {
            QCOMPARE(OTP::Base32Encode(bytes), text);
            bool ok = false;
            QCOMPARE(OTP::Base32Decode(text, &ok), bytes);
            QVERIFY(ok);
        }
        bool ok = false;
        QCOMPARE(OTP::Base32Decode(u"mzxw-6ytb oi======"_s, &ok), "foobar");
        QVERIFY(ok);
        for (const auto &bad : {u"MZXW1"_s, u"MZXW8"_s, u"ключ"_s}) {
            OTP::Base32Decode(bad, &ok);
            QVERIFY2(!ok, qPrintable(bad));
        }
        QCOMPARE(OTP::NormalizeSecret(u"mzxw 6ytb oi"_s), u"MZXW6YTBOI"_s);
        QCOMPARE(OTP::NormalizeSecret(u"0"_s), QString());
        QCOMPARE(OTP::NormalizeSecret(u"A"_s), QString()); // not a whole byte
    }

    void hotp() {
        const QStringList codes = {u"755224"_s, u"287082"_s, u"359152"_s, u"969429"_s, u"338314"_s,
                                   u"254676"_s, u"287922"_s, u"162583"_s, u"399871"_s, u"520489"_s};
        auto e = entry("12345678901234567890", OTP::Type::HOTP, OTP::Algorithm::SHA1, 6);
        for (e.counter = 0; e.counter < codes.size(); ++e.counter) QCOMPARE(OTP::GenerateCode(e), codes[e.counter]);
        QCOMPARE(OTP::SecondsRemaining(e), 0);
    }

    void totp() {
        const auto sha1 = entry("12345678901234567890");
        const auto sha256 = entry("12345678901234567890123456789012", OTP::Type::TOTP, OTP::Algorithm::SHA256);
        const auto sha512 = entry("1234567890123456789012345678901234567890123456789012345678901234", OTP::Type::TOTP, OTP::Algorithm::SHA512);
        const struct { qint64 time; QString a, b, c; } rows[] = {
            {59, u"94287082"_s, u"46119246"_s, u"90693936"_s},
            {1111111109, u"07081804"_s, u"68084774"_s, u"25091201"_s},
            {1111111111, u"14050471"_s, u"67062674"_s, u"99943326"_s},
            {1234567890, u"89005924"_s, u"91819424"_s, u"93441116"_s},
            {2000000000, u"69279037"_s, u"90698825"_s, u"38618901"_s},
            {20000000000, u"65353130"_s, u"77737706"_s, u"47863826"_s},
        };
        for (const auto &row : rows) {
            QCOMPARE(OTP::GenerateCode(sha1, row.time), row.a);
            QCOMPARE(OTP::GenerateCode(sha256, row.time), row.b);
            QCOMPARE(OTP::GenerateCode(sha512, row.time), row.c);
        }
        QCOMPARE(OTP::SecondsRemaining(sha1, 60), 30);
        QCOMPARE(OTP::SecondsRemaining(sha1, 89), 1);
        auto ten = sha1;
        ten.digits = 10;
        QCOMPARE(OTP::GenerateCode(ten, 59).size(), 10);
    }

    void validate() {
        auto e = entry("12345678901234567890");
        QCOMPARE(OTP::Validate(e), QString());
        const auto refused = [&](auto change) {
            auto bad = e;
            change(bad);
            return !OTP::Validate(bad).isEmpty() && OTP::GenerateCode(bad, 59).isEmpty();
        };
        QVERIFY(refused([](auto &b) { b.secret = u"  "_s; }));
        QVERIFY(refused([](auto &b) { b.secret = u"0189"_s; }));
        QVERIFY(refused([](auto &b) { b.digits = 3; }));
        QVERIFY(refused([](auto &b) { b.digits = 11; }));
        QVERIFY(refused([](auto &b) { b.period = 0; }));
        QVERIFY(refused([](auto &b) { b.period = 3601; }));
        e.type = OTP::Type::HOTP;
        e.period = 0; // does not matter there
        QCOMPARE(OTP::Validate(e), QString());
    }

    void links() {
        auto e = entry("12345678901234567890", OTP::Type::TOTP, OTP::Algorithm::SHA256, 7);
        e.period = 45;
        e.name = u"имя + почта: a&b"_s;
        e.issuer = u"A+B & Co"_s;
        const auto link = OTP::ExportToLink(e);
        QVERIFY2(!QUrl(link).query(QUrl::FullyEncoded).contains(u'+'), "other programs read a plus as a space");
        QStringList problems;
        auto back = OTP::ParseAny(link, &problems);
        QCOMPARE(problems, QStringList());
        QCOMPARE(back.size(), 1);
        same(back[0], e);

        auto h = entry("12345678901234567890", OTP::Type::HOTP, OTP::Algorithm::SHA1, 6);
        h.counter = 41;
        back = OTP::ParseAny(OTP::ExportToLink(h));
        QCOMPARE(back.size(), 1);
        same(back[0], h);

        back = OTP::ParseAny(u"OTPAUTH://TOTP/Shop:%20bob?secret=mzxw6ytboi&issuer=Better"_s);
        QCOMPARE(back.size(), 1);
        QCOMPARE(back[0].issuer, u"Better"_s);
        QCOMPARE(back[0].name, u"bob"_s);
        QCOMPARE(back[0].secret, u"MZXW6YTBOI"_s);
        QCOMPARE(back[0].digits, 6);
        QCOMPARE(back[0].period, 30);
    }

    // Anything that would give wrong codes is refused with the reason, and the secret is never repeated in it.
    void badLinks() {
        for (const auto &query : {u"secret=MZXW6YTBOI&algorithm=MD5"_s, u"secret=MZXW6YTBOI&digits=12"_s, u"secret=MZXW6YTBOI&digits=x"_s,
                                  u"secret=MZXW6YTBOI&period=0"_s, u"secret=MZXW6YTBOI0"_s, u"algorithm=SHA1"_s}) {
            QStringList problems;
            QCOMPARE(OTP::ParseAny(u"otpauth://totp/bob?"_s + query, &problems).size(), 0);
            QCOMPARE(problems.size(), 1);
            QVERIFY2(!problems[0].contains(u"MZXW"_s), qPrintable(problems[0]));
        }
        QStringList problems;
        QCOMPARE(OTP::ParseAny(u"otpauth://steam/bob?secret=MZXW6YTBOI\notpauth://hotp/bob?secret=MZXW6YTBOI&counter=-1"_s, &problems).size(), 0);
        QCOMPARE(problems.size(), 2);
        // The other type's parameter does not matter.
        QCOMPARE(OTP::ParseAny(u"otpauth://totp/bob?secret=MZXW6YTBOI&counter=-1"_s).size(), 1);
    }

    void migration() {
        QList<OTP::Entry> entries;
        for (int i = 0; i < 40; ++i) { // enough different bytes for every character of Base64
            entries << entry(QCryptographicHash::hash(QByteArray::number(i), QCryptographicHash::Sha1), i % 2 ? OTP::Type::HOTP : OTP::Type::TOTP,
                             static_cast<OTP::Algorithm>(i % 3), i % 4 ? 6 : 8);
            if (i % 2) entries.last().counter = i * 1000;
        }
        const auto link = OTP::ExportToMigrationLink(entries);
        QVERIFY(link.startsWith(u"otpauth-migration://offline?data="_s));
        QVERIFY2(!QUrl(link).query(QUrl::FullyEncoded).contains(u'+'), "Google Authenticator reads a plus as a space");
        const auto back = OTP::ParseAny(link);
        QCOMPARE(back.size(), entries.size());
        for (int i = 0; i < back.size(); ++i) same(back[i], entries[i]);
        QCOMPARE(OTP::ExportToMigrationLink({}), QString());
    }

    void migrationFromOutside() {
        // Written by hand: secret "foobar", name "n", issuer "i", SHA1, six digits, TOTP, then the version fields.
        const auto made = QByteArray::fromHex("0a14" "0a06666f6f626172" "12016e" "1a0169" "2001" "2801" "3002" "1001" "1801" "2000");
        const auto link = [](const QByteArray &bytes) {
            return u"otpauth-migration://offline?data="_s + QString::fromLatin1(QUrl::toPercentEncoding(QString::fromLatin1(bytes.toBase64())));
        };
        const auto good = OTP::ParseAny(link(made));
        QCOMPARE(good.size(), 1);
        QCOMPARE(good[0].secret, u"MZXW6YTBOI"_s);
        QCOMPARE(good[0].name, u"n"_s);
        QCOMPARE(good[0].issuer, u"i"_s);

        const auto refused = [&](const QByteArray &bytes) {
            QStringList problems;
            const auto got = OTP::ParseAny(link(bytes), &problems);
            return got.isEmpty() && problems.size() == 1;
        };
        auto md5 = made;
        md5.replace(QByteArray::fromHex("2001280130"), QByteArray::fromHex("2004280130"));
        QVERIFY(md5 != made);
        QVERIFY(refused(md5));
        QVERIFY(refused(made.left(12))); // cut off
        QVERIFY(refused(QByteArray::fromHex("0a0312016e")));
        for (int cut = 1; cut < made.size(); ++cut) OTP::ParseAny(link(made.left(cut))); // must not read past the end
    }

    void json() {
        auto h = entry("12345678901234567890", OTP::Type::HOTP, OTP::Algorithm::SHA512, 8);
        h.counter = 5;
        auto t = entry("12345678901234567890");
        t.issuer.clear();
        t.period = 60;
        const auto text = QString::fromUtf8(OTP::ExportToJson({h, t}));
        const auto back = OTP::ParseAny(text);
        QCOMPARE(back.size(), 2);
        same(back[0], h);
        same(back[1], t);

        QStringList problems;
        const auto some = OTP::ParseAny(uR"([{"secret":"MZXW6YTBOI","digits":"8","period":60},{"secret":"MZXW6YTBOI","digits":6.5},7,{"name":"x"},
                                           {"secret":"MZXW6YTBOI","type":"hotp","counter":-2},{"secret":"MZXW6YTBOI","algorithm":"SHA-256"}])"_s, &problems);
        QCOMPARE(some.size(), 2);
        QCOMPARE(some[0].digits, 8);
        QCOMPARE(some[0].period, 60);
        QCOMPARE(some[1].algorithm, OTP::Algorithm::SHA256);
        QCOMPARE(problems.size(), 4);

        for (const auto &bad : {u"{"_s, u"[]"_s, u"{\"otp\":[]}"_s}) {
            problems.clear();
            QCOMPARE(OTP::ParseAny(bad, &problems).size(), 0);
            QCOMPARE(problems.size(), 1);
        }
    }

    void plainText() {
        QStringList problems;
        auto got = OTP::ParseAny(u"gezd gnbv gy3t qojq\n\n  GEZDGNBVGY3TQOJQ  \r\n"_s, &problems);
        QCOMPARE(got.size(), 2);
        QCOMPARE(got[0].secret, u"GEZDGNBVGY3TQOJQ"_s);
        QCOMPARE(problems, QStringList());

        got = OTP::ParseAny(u"MZXW6"_s, &problems);
        QCOMPARE(got.size(), 0);
        QCOMPARE(problems.size(), 1);
        problems.clear();
        got = OTP::ParseAny(u"this is a letter to a friend\nGEZDGNBVGY3TQOJ1"_s, &problems);
        QCOMPARE(got.size(), 0);
        QCOMPARE(problems.size(), 2);
        QVERIFY(problems[0].contains(u"this is a letter"_s));
        QVERIFY(!problems[1].contains(u"GEZD"_s)); // may be a secret with a typing error
        QCOMPARE(OTP::ParseAny(u"  "_s, &problems).size(), 0);
    }
};

QTEST_GUILESS_MAIN(TestOtp)
#include "tst_otp.moc"
