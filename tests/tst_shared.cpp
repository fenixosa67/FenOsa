// FenOsa · 2026-12-23 · GPL-3.0
// Small modules that every part of the program uses: countries, device details, notices, mirrors, the address in the home network.
#include "include/base/Countries.h"
#include "include/base/Notice.h"
#include "include/configs/RuleSetMirror.h"
#include "include/device/Device.h"
#include "include/net/LocalNetwork.h"

#include <QtTest>

#include <QTemporaryDir>

using namespace Qt::StringLiterals;

namespace {
    void put(const QString &path, const QByteArray &text) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text);
    }

    LocalNetwork::Adapter adapter(const QString &name, const QStringList &addresses, int index = 1,
                                  QNetworkInterface::InterfaceType type = QNetworkInterface::Ethernet) {
        LocalNetwork::Adapter result{name, name, type, QNetworkInterface::IsUp | QNetworkInterface::IsRunning, index, {}};
        for (const auto &address : addresses) result.addresses << QHostAddress(address);
        return result;
    }

    QString pick(const QList<LocalNetwork::Adapter> &adapters, const QString &outgoing = {}) {
        QString last;
        return LocalNetwork::PickLanAddress(adapters, outgoing, last);
    }
}

class TestShared : public QObject {
    Q_OBJECT

private slots:
    void countries() {
        for (const auto &[name, code] : {std::pair{u"Germany"_s, u"DE"_s}, {u"  germany "_s, u"DE"_s}, {u"Russian Federation"_s, u"RU"_s},
                                         {u"Russia"_s, u"RU"_s}, {u"The Netherlands"_s, u"NL"_s}, {u"Bosnia And Herzegovina"_s, u"BA"_s},
                                         {u"Cote D'Ivoire"_s, u"CI"_s}, {u"Côte d’Ivoire"_s, u"CI"_s}, {u"Saint Lucia"_s, u"LC"_s},
                                         {u"Korea, Republic of"_s, u"KR"_s}, {u"United States of America"_s, u"US"_s}, {u"Viet Nam"_s, u"VN"_s},
                                         {u"Congo, The Democratic Republic of the"_s, u"CD"_s}, {u"Congo"_s, u"CG"_s}, {u"Kosovo"_s, u"XK"_s}}) {
            QVERIFY2(Countries::CodeOf(name) == code, qPrintable(name + u": "_s + Countries::CodeOf(name)));
        }
        QCOMPARE(Countries::CodeOf(u"Atlantis"_s), QString());
        QCOMPARE(Countries::CodeOf({}), QString());
        QCOMPARE(Countries::NameOf(u"de"_s), u"Germany"_s);
        QCOMPARE(Countries::NameOf(u"ZZ"_s), QString());
        QCOMPARE(Countries::NameOf(u"001"_s), QString()); // the whole world is not a country
        QCOMPARE(Countries::FlagOf(u"de"_s), u"🇩🇪"_s);
        QCOMPARE(Countries::FlagOf(u"D"_s), QString());
        QCOMPARE(Countries::FlagOf(u"D1"_s), QString());
        // Every country that Qt knows is found by the name that is shown for it.
        for (int id = QLocale::AnyTerritory + 1; id <= QLocale::LastTerritory; ++id) {
            const auto code = QLocale::territoryToCode(static_cast<QLocale::Territory>(id));
            if (code.size() == 2) QVERIFY2(Countries::CodeOf(Countries::NameOf(code)) == code, qPrintable(code + u' ' + Countries::NameOf(code)));
        }
    }

    void deviceIds() {
        QTemporaryDir folder;
        const auto path = folder.filePath(u"id"_s);
        const QByteArray good = "0123456789abcdefABCDEF0123456789";
        put(path, good + "\n");
        QCOMPARE(Device::IdFromFile(path), QString::fromLatin1(good));
        for (const auto &bad : {QByteArray("uninitialized\n"), QByteArray(), good.chopped(1), good + "0", QByteArray(32, 'g')}) {
            put(path, bad);
            QVERIFY2(Device::IdFromFile(path).isEmpty(), bad);
        }
        QCOMPARE(Device::IdFromFile(folder.filePath(u"none"_s)), QString());

        const auto id = Device::MadeUpId(folder.path());
        QCOMPARE(id.size(), 32);
        QCOMPARE(Device::MadeUpId(folder.path()), id);
        QCOMPARE(Device::MadeUpId({}), QString());
        QCOMPARE(Device::MadeUpId(folder.filePath(u"no such folder"_s)), QString()); // rather none than another one every time
    }

    void device() {
        const auto &details = Device::Details();
        QVERIFY(!details.os.isEmpty());
        QVERIFY(!details.osVersion.isEmpty());
        QVERIFY(!details.model.isEmpty());
        QCOMPARE(&Device::Details(), &details);
    }

    void mirrors() {
        using Configs::Mirror;
        const auto file = u"https://raw.githubusercontent.com/owner/rules/release/geo/ru%20x.srs"_s;
        QCOMPARE(Configs::OnMirror(file, Mirror::GitHub), file);
        QCOMPARE(Configs::OnMirror(file, Mirror::Cloudflare), u"https://testingcf.jsdelivr.net/gh/owner/rules@release/geo/ru%20x.srs"_s);
        QCOMPARE(Configs::OnMirror(file, Mirror::GCore), u"https://gcore.jsdelivr.net/gh/owner/rules@release/geo/ru%20x.srs"_s);
        QCOMPARE(Configs::OnMirror(file, Mirror::Cdn), u"https://cdn.jsdelivr.net/gh/owner/rules@release/geo/ru%20x.srs"_s);
        for (const auto &other : {u"https://example.com/a/b/c/d.srs"_s, u"https://raw.githubusercontent.com/owner/rules"_s, u"not a url"_s, QString()}) {
            QCOMPARE(Configs::OnMirror(other, Mirror::Fastly), other);
        }
    }

    void notices() {
        PostNotice({NoticeLevel::Info, u"a"_s, u"1"_s});
        PostNotice({NoticeLevel::Error, u"b"_s, u"2"_s});
        QStringList seen;
        SetNoticeSink([&](const Notice &notice) {
            seen << notice.title;
            if (notice.title == "b"_L1) PostNotice({NoticeLevel::Info, u"c"_s, {}}); // from the receiver itself
        });
        QVERIFY(seen.isEmpty()); // not before the main loop runs
        QTRY_COMPARE(seen, (QStringList{u"a"_s, u"b"_s, u"c"_s}));

        SetNoticeSink({});
        for (int i = 0; i < 40; ++i) PostNotice({NoticeLevel::Info, QString::number(i), {}});
        seen.clear();
        SetNoticeSink([&](const Notice &notice) { seen << notice.title; });
        QTRY_COMPARE(seen.size(), 32);
        QCOMPARE(seen.first(), u"8"_s);
        QCOMPARE(seen.last(), u"39"_s);
        SetNoticeSink({});
    }

    void homeAddress() {
        QCOMPARE(pick({}), QString());
        QCOMPARE(pick({adapter(u"eth0"_s, {u"fe80::1"_s, u"192.168.1.5"_s})}), u"192.168.1.5"_s);
        QCOMPARE(pick({adapter(u"fenosa-tun"_s, {u"172.19.0.1"_s}), adapter(u"wg0"_s, {u"10.0.0.2"_s})}), QString());
        QCOMPARE(pick({adapter(u"vEthernet (WSL)"_s, {u"172.20.0.1"_s}, 1), adapter(u"eth0"_s, {u"10.1.1.1"_s}, 2)}), u"10.1.1.1"_s);
        QCOMPARE(pick({adapter(u"eth0"_s, {u"203.0.113.4"_s}, 1), adapter(u"wlan0"_s, {u"192.168.0.2"_s}, 2, QNetworkInterface::Wifi)}), u"192.168.0.2"_s);
        QCOMPARE(pick({adapter(u"eth0"_s, {u"fd00::5"_s})}), u"[fd00::5]"_s);
        auto down = adapter(u"eth0"_s, {u"192.168.1.5"_s});
        down.flags = QNetworkInterface::IsUp;
        QCOMPARE(pick({down}), QString());

        // The tunnel takes the outgoing address over; the one from before it stays right while the card still has it.
        const QList two{adapter(u"eth0"_s, {u"192.168.1.5"_s}, 1), adapter(u"wlan0"_s, {u"192.168.2.6"_s}, 2)};
        QString last;
        QCOMPARE(LocalNetwork::PickLanAddress(two, u"192.168.2.6"_s, last), u"192.168.2.6"_s);
        QCOMPARE(LocalNetwork::PickLanAddress(two, u"172.19.0.1"_s, last), u"192.168.2.6"_s);
        QCOMPARE(LocalNetwork::PickLanAddress({two[0]}, u"172.19.0.1"_s, last), u"192.168.1.5"_s);
    }
};

QTEST_GUILESS_MAIN(TestShared)
#include "tst_shared.moc"
