// FenOsa · 2026-12-22 · GPL-3.0
#include <QtTest>

#include "include/base/Compatibility.h"

using namespace Fenosa;
using namespace Qt::StringLiterals;

class TestCompat : public QObject {
    Q_OBJECT

private slots:
    void readsBothSchemes_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("route");
        QTest::addColumn<bool>("any");
        QTest::newRow("new") << u"fenosa://route/abc"_s << true << true;
        QTest::newRow("old") << u"throne://route/abc"_s << true << true;
        QTest::newRow("case") << u"FenOsa://Route/abc"_s << true << true;
        QTest::newRow("other command") << u"fenosa://add/abc"_s << false << true;
        QTest::newRow("longer command") << u"fenosa://routes/abc"_s << false << true;
        QTest::newRow("no slash") << u"fenosa://route"_s << false << true;
        QTest::newRow("foreign scheme") << u"https://route/abc"_s << false << false;
        QTest::newRow("prefix of the scheme") << u"xfenosa://route/abc"_s << false << false;
        QTest::newRow("no scheme") << u"://route/abc"_s << false << false;
        QTest::newRow("text") << u"route/abc"_s << false << false;
        QTest::newRow("empty") << QString() << false << false;
    }

    void readsBothSchemes() {
        QFETCH(QString, text);
        QFETCH(bool, route);
        QFETCH(bool, any);
        QCOMPARE(Compat::isLink(text, "route"_L1), route);
        QCOMPARE(Compat::isLink(text), any);
    }

    void writesTheNewSchemeOnly() {
        const auto link = Compat::link("route"_L1, "eyJ9"_L1);
        QCOMPARE(link, u"fenosa://route/eyJ9"_s);
        QVERIFY(Compat::isLink(link, "route"_L1));
    }

    void readsTheOldVmessField() {
        QCOMPARE(Compat::vmessExtra({{"throneExtra", "a"}}), u"a"_s);
        QCOMPARE(Compat::vmessExtra({{"fenosaExtra", "b"}}), u"b"_s);
        QCOMPARE(Compat::vmessExtra({{"throneExtra", "a"}, {"fenosaExtra", "b"}}), u"b"_s);
        QCOMPARE(Compat::vmessExtra({}), QString());
    }

    void readsOldBackups() {
        QVERIFY(Compat::isBackupMagic({'F', 'N', 'S', 'A'}));
        QVERIFY(Compat::isBackupMagic({'T', 'H', 'R', 'N'}));
        QVERIFY(!Compat::isBackupMagic({'P', 'K', '\3', '\4'}));
        QVERIFY(Compat::isBackupFileName(u"a.fenosabackup"));
        QVERIFY(Compat::isBackupFileName(u"a.THRBACKUP"));
        QVERIFY(!Compat::isBackupFileName(u"a.zip"));
    }
};

QTEST_GUILESS_MAIN(TestCompat)
#include "tst_compat.moc"
