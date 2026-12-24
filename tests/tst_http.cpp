// FenOsa · 2026-12-23 · GPL-3.0
// Http.cpp against a server of our own on this computer. The settings and the route are the ones given here.
#include "include/base/App.h"
#include "include/net/Http.h"

#include <QtTest>

#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include <thread>

using namespace Qt::StringLiterals;

namespace {
    Http::Policy policy;
    Http::Route route;

    // Answers every request with what the test has put under its path, and keeps what it was asked.
    class Server : public QTcpServer {
    public:
        QHash<QByteArray, QByteArray> answers;
        QList<QByteArray> asked;

        Server() {
            connect(this, &QTcpServer::newConnection, this, [this] {
                auto *socket = nextPendingConnection();
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
                    auto text = socket->property("text").toByteArray() + socket->readAll();
                    socket->setProperty("text", text);
                    if (!text.contains("\r\n\r\n")) return;
                    asked << text;
                    const auto target = text.split(' ').value(1);
                    socket->write(answers.value(target.startsWith("http") ? QUrl(QString::fromLatin1(target)).path().toLatin1() : target,
                                                "HTTP/1.1 404 Not Found\r\nContent-Length: 4\r\nConnection: close\r\n\r\ngone"));
                    socket->disconnectFromHost();
                });
            });
            listen(QHostAddress::LocalHost);
        }

        [[nodiscard]] QString url(const QString &path) const { return u"http://127.0.0.1:%1%2"_s.arg(serverPort()).arg(path); }

        void page(const QByteArray &path, const QByteArray &body, const QByteArray &status = "200 OK", const QByteArray &headers = {}) {
            answers[path] = "HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n" + headers + "\r\n" + body;
        }
    };

    // The calls block, so they run on a thread of their own, as in the program, while the server runs here.
    template <class Work>
    auto elsewhere(Work work) {
        decltype(work()) result;
        std::atomic_bool done = false;
        std::thread thread([&] {
            result = work();
            done = true;
        });
        while (!done) QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        thread.join();
        return result;
    }

    Http::Response get(const QString &url, const Http::Options &options = {}) {
        return elsewhere([&] { return Http::Get(url, options); });
    }

    QByteArray contentOf(const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("(no file)");
    }
}

namespace Http {
    Policy CurrentPolicy() { return policy; }
    Route RouteFor(bool, bool) { return route; }
}

class TestHttp : public QObject {
    Q_OBJECT

private slots:
    void init() {
        policy = {u"FenOsa/test"_s, true, {}};
        route = {};
        Http::SetProgressSink({});
    }

    void answer() {
        Server server;
        server.page("/list", "servers", "200 OK", "Subscription-Userinfo: upload=1\r\n");
        const auto response = get(server.url(u"/list"_s), {.headers = {{"X-HWID", "id"}}});
        QCOMPARE(response.error, QString());
        QCOMPARE(response.status, 200);
        QCOMPARE(response.data, "servers");
        QCOMPARE(response.header("subscription-userinfo"), u"upload=1"_s);
        QCOMPARE(response.header("no-such"), QString());
        QVERIFY(server.asked.value(0).toLower().contains("user-agent: fenosa/test\r\n"));
        QVERIFY(server.asked.value(0).toLower().contains("x-hwid: id\r\n"));
        get(server.url(u"/list"_s), {.userAgent = u"other"_s});
        QVERIFY(server.asked.value(1).toLower().contains("user-agent: other\r\n"));
    }

    void failures() {
        Server server;
        const auto missing = get(server.url(u"/missing"_s));
        QCOMPARE(missing.status, 404);
        QVERIFY(!missing.error.isEmpty());
        QCOMPARE(missing.data, "gone"); // a provider explains there what is wrong

        QTcpServer closed;
        closed.listen(QHostAddress::LocalHost);
        const auto port = closed.serverPort();
        closed.close();
        const auto nobody = get(u"http://127.0.0.1:%1/"_s.arg(port));
        QCOMPARE(nobody.status, 0);
        QVERIFY(!nobody.error.isEmpty());
    }

    void lengthLimit() {
        Server server;
        server.page("/big", QByteArray(3 * 1024 * 1024, 'x'));
        const auto cut = get(server.url(u"/big"_s), {.maxBytes = 1024 * 1024});
        QVERIFY(cut.data.isEmpty());
        QCOMPARE(cut.error, u"Response larger than 1 MB"_s);
        const auto whole = get(server.url(u"/big"_s), {.maxBytes = 3 * 1024 * 1024});
        QCOMPARE(whole.error, QString());
        QCOMPARE(whole.data.size(), 3 * 1024 * 1024);
    }

    void redirects() {
        Server first, second;
        second.page("/list", "servers");
        first.answers["/moved"] = "HTTP/1.1 302 Found\r\nLocation: " + second.url(u"/list"_s).toLatin1() + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        QCOMPARE(get(first.url(u"/moved"_s)).data, "servers");
        const auto kept = get(first.url(u"/moved"_s), {.headers = {{"X-HWID", "id"}}, .sameOriginOnly = true});
        QVERIFY(!kept.error.isEmpty());
        QCOMPARE(second.asked.size(), 1); // the device ID has not left for the other server
    }

    void ways() {
        Server server;
        server.page("/list", "servers");
        route.error = u"no profile"_s;
        QCOMPARE(get(server.url(u"/list"_s)).error, u"no profile"_s);
        QCOMPARE(elsewhere([&] { return Http::Download(server.url(u"/list"_s), u"list"_s); }), u"no profile"_s);
        QVERIFY(server.asked.isEmpty());

        // An http address goes to the proxy as a whole. The proxy here is the same server.
        route = {QNetworkProxy(QNetworkProxy::HttpProxy, u"127.0.0.1"_s, server.serverPort()), {}};
        QCOMPARE(get(u"http://fenosa.test/list"_s).data, "servers");
        QVERIFY(server.asked.value(0).startsWith("GET http://fenosa.test/list "));
    }

    void download() {
        QTemporaryDir folder;
        policy.folder = folder.path();
        const auto path = folder.filePath(u"geo.dat"_s);
        const auto load = [](const QString &url) { return elsewhere([&] { return Http::Download(url, u"geo.dat"_s); }); };
        Server server;
        const auto body = QByteArray(5 * 1024 * 1024 / 2, 'd') + "end";
        server.page("/geo", body);

        QList<std::optional<Http::Progress>> told;
        Http::SetProgressSink([&](const auto &progress) { told << progress; });
        QCOMPARE(load(server.url(u"/geo"_s)), QString());
        QCOMPARE(contentOf(path), body);
        QTRY_VERIFY(!told.isEmpty() && !told.last().has_value());
        QVERIFY(told.size() > 1);
        QCOMPARE(told.first()->fileName, u"geo.dat"_s);
        QCOMPARE(told.first()->total, body.size());
        QCOMPARE(told.at(told.size() - 2)->received, body.size());

        // None of these may touch the file that is there.
        server.page("/empty", "");
        server.answers["/cut"] = "HTTP/1.1 200 OK\r\nContent-Length: 100\r\nConnection: close\r\n\r\nonly this";
        QVERIFY(!load(server.url(u"/missing"_s)).isEmpty());
        QVERIFY(!load(server.url(u"/empty"_s)).isEmpty());
        QVERIFY(!load(server.url(u"/cut"_s)).isEmpty());
        QCOMPARE(contentOf(path), body);
        QCOMPARE(QDir(folder.path()).entryList(QDir::Files), QStringList{u"geo.dat"_s});

        policy.folder = folder.filePath(u"no such folder"_s);
        QCOMPARE(load(server.url(u"/geo"_s)), u"Could not open file."_s);
    }
};

QTEST_GUILESS_MAIN(TestHttp)
#include "tst_http.moc"
