// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/CoreChannel.h"

#include <QLocalServer>
#include <QLocalSocket>
#include <QTest>
#include <QtEndian>

#include <future>
#include <memory>

using API::CoreChannel;
using Outcome = CoreChannel::Outcome;
using namespace std::chrono_literals;

namespace {
    struct Asked {
        quint32 number;
        QByteArray method;
        QByteArray data;
    };

    QByteArray answerBytes(quint32 number, const QByteArray &data, bool isRefused = false) {
        QByteArray bytes(9, '\0');
        qToLittleEndian(number, bytes.data());
        bytes[4] = isRefused ? 1 : 0;
        qToLittleEndian(static_cast<quint32>(data.size()), bytes.data() + 5);
        return bytes + data;
    }
}

class TestChannel : public QObject {
    Q_OBJECT

    QLocalServer m_server;
    QByteArray m_bytes;

    // The core connects to the program, so it holds the other end.
    std::unique_ptr<QLocalSocket> join(CoreChannel &channel) {
        auto core = std::make_unique<QLocalSocket>();
        core->connectToServer(m_server.serverName());
        if (!m_server.waitForNewConnection(5000)) qFatal("no connection");
        channel.use(m_server.nextPendingConnection());
        m_bytes.clear();
        return core;
    }

    Asked nextQuestion(QLocalSocket &core) {
        const auto has = [&](qsizetype size) {
            return QTest::qWaitFor([&] { m_bytes += core.readAll(); return m_bytes.size() >= size; }, 5000);
        };
        if (!has(6)) return {};
        Asked asked;
        asked.number = qFromLittleEndian<quint32>(m_bytes.constData());
        const qsizetype methodSize = qFromLittleEndian<quint16>(m_bytes.constData() + 4);
        if (!has(6 + methodSize + 4)) return {};
        asked.method = m_bytes.mid(6, methodSize);
        const qsizetype dataSize = qFromLittleEndian<quint32>(m_bytes.constData() + 6 + methodSize);
        const qsizetype whole = 6 + methodSize + 4 + dataSize;
        if (!has(whole)) return {};
        asked.data = m_bytes.mid(whole - dataSize, dataSize);
        m_bytes.remove(0, whole);
        return asked;
    }

    static std::future<CoreChannel::Answer> ask(CoreChannel &channel, const QByteArray &method, const QByteArray &data = {},
                                                std::chrono::milliseconds timeout = 5s) {
        return std::async(std::launch::async, [&channel, method, data, timeout] { return channel.ask(method, data, timeout); });
    }

    static CoreChannel::Answer wait(std::future<CoreChannel::Answer> &answer) {
        // The sockets of the core's end need the events of this thread.
        if (!QTest::qWaitFor([&] { return answer.wait_for(0ms) == std::future_status::ready; }, 10000)) qFatal("no answer");
        return answer.get();
    }

private slots:
    void initTestCase() {
        QVERIFY(m_server.listen(QStringLiteral("fenosa-channel-test-%1").arg(QCoreApplication::applicationPid())));
    }

    void asksNobodyBeforeTheCoreConnects() {
        CoreChannel channel;
        QVERIFY(!channel.isConnected());
        QCOMPARE(channel.ask("Start", {}, 5s).outcome, Outcome::NotConnected);
    }

    void carriesQuestionAndAnswer() {
        CoreChannel channel;
        const auto core = join(channel);
        QVERIFY(channel.isConnected());
        const QByteArray data("\0\1\xff two", 7);
        auto answer = ask(channel, "Start", data);
        const auto asked = nextQuestion(*core);
        QCOMPARE(asked.method, "Start");
        QCOMPARE(asked.data, data);
        core->write(answerBytes(asked.number, data + data));
        const auto got = wait(answer);
        QCOMPARE(got.outcome, Outcome::Answered);
        QCOMPARE(got.data, data + data);
    }

    void givesTheReasonOfARefusal() {
        CoreChannel channel;
        const auto core = join(channel);
        auto answer = ask(channel, "Start");
        core->write(answerBytes(nextQuestion(*core).number, "no such file", true));
        const auto got = wait(answer);
        QCOMPARE(got.outcome, Outcome::Refused);
        QCOMPARE(got.data, "no such file");
    }

    void takesAnswersInAnyOrder() {
        CoreChannel channel;
        const auto core = join(channel);
        auto first = ask(channel, "First");
        const auto askedFirst = nextQuestion(*core);
        auto second = ask(channel, "Second");
        const auto askedSecond = nextQuestion(*core);
        QVERIFY(askedFirst.number != askedSecond.number);
        core->write(answerBytes(askedSecond.number, "2") + answerBytes(askedFirst.number, "1"));
        QCOMPARE(wait(second).data, "2");
        QCOMPARE(wait(first).data, "1");
    }

    void putsPiecesTogether() {
        CoreChannel channel;
        const auto core = join(channel);
        auto answer = ask(channel, "Long");
        const QByteArray data(300000, 'x');
        const QByteArray bytes = answerBytes(nextQuestion(*core).number, data);
        for (const auto &[from, size] : {std::pair<qsizetype, qsizetype>{0, 3}, {3, 7}, {10, 200000}, {200010, bytes.size()}}) {
            core->write(bytes.mid(from, size));
            core->flush();
            QTest::qWait(20);
        }
        QCOMPARE(wait(answer).data, data);
    }

    void doesNotWaitForever() {
        CoreChannel channel;
        const auto core = join(channel);
        auto late = ask(channel, "Slow", {}, 50ms);
        const auto askedLate = nextQuestion(*core);
        QCOMPARE(wait(late).outcome, Outcome::TimedOut);
        // An answer that comes after all is not taken for that of another question.
        auto next = ask(channel, "Next");
        const auto askedNext = nextQuestion(*core);
        core->write(answerBytes(askedLate.number, "late") + answerBytes(askedNext.number, "next"));
        QCOMPARE(wait(next).data, "next");
    }

    void givesUpWhenTheCoreGoes() {
        CoreChannel channel;
        const auto core = join(channel);
        auto answer = ask(channel, "Start");
        nextQuestion(*core);
        core->disconnectFromServer();
        QCOMPARE(wait(answer).outcome, Outcome::Lost);
        QVERIFY(!channel.isConnected());
        QCOMPARE(channel.ask("Start", {}, 5s).outcome, Outcome::NotConnected);
    }

    void goesOnWithTheNextCore() {
        CoreChannel channel;
        const auto before = join(channel);
        auto lost = ask(channel, "Start");
        nextQuestion(*before);
        const auto after = join(channel);
        QCOMPARE(wait(lost).outcome, Outcome::Lost);
        // The end of the one before no longer matters.
        before->disconnectFromServer();
        QTest::qWait(50);
        QVERIFY(channel.isConnected());
        auto answer = ask(channel, "Start");
        reply(*after, "new");
        QCOMPARE(wait(answer).data, "new");
    }

    void closesTheConnectionAtTheEnd() {
        auto channel = std::make_unique<CoreChannel>();
        const auto core = join(*channel);
        channel.reset();
        QVERIFY(QTest::qWaitFor([&] { return core->state() == QLocalSocket::UnconnectedState; }, 5000));
    }

private:
    void reply(QLocalSocket &socket, const QByteArray &data) {
        socket.write(answerBytes(nextQuestion(socket).number, data));
    }
};

QTEST_GUILESS_MAIN(TestChannel)
#include "tst_channel.moc"
