// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/CoreChannel.h"

#include <QLocalSocket>
#include <QtEndian>

#include <utility>

namespace API {
    namespace {
        constexpr qsizetype answerHeadSize = 4 + 1 + 4;

        template<typename Number>
        void append(QByteArray &bytes, qsizetype value) {
            const Number number = qToLittleEndian(static_cast<Number>(value));
            bytes.append(reinterpret_cast<const char *>(&number), sizeof number);
        }

        QByteArray questionBytes(quint32 number, const QByteArray &method, const QByteArray &data) {
            QByteArray bytes;
            bytes.reserve(4 + 2 + method.size() + 4 + data.size());
            append<quint32>(bytes, number);
            append<quint16>(bytes, method.size());
            bytes += method;
            append<quint32>(bytes, data.size());
            bytes += data;
            return bytes;
        }
    }

    CoreChannel::CoreChannel() : m_home(new QObject) {
        m_home->moveToThread(&m_thread);
        QObject::connect(&m_thread, &QThread::finished, m_home, &QObject::deleteLater);
        m_thread.setObjectName(QStringLiteral("core channel"));
        m_thread.start();
    }

    CoreChannel::~CoreChannel() {
        {
            const std::lock_guard lock(m_mutex);
            m_socket = nullptr;
            giveUpAll();
        }
        // After all that is asked of the thread already: a socket it has not taken yet would stay open.
        QMetaObject::invokeMethod(m_home, [this] { m_thread.quit(); }, Qt::QueuedConnection);
        m_thread.wait();
    }

    void CoreChannel::use(QLocalSocket *socket) {
        socket->setParent(nullptr);
        socket->moveToThread(&m_thread);
        const std::lock_guard lock(m_mutex);
        giveUpAll();
        QLocalSocket *before = std::exchange(m_socket, socket);
        // In the order of the calls, so that nothing is written to it before this.
        QMetaObject::invokeMethod(m_home, [this, socket, before] {
            if (before != nullptr) {
                before->disconnect(m_home);
                before->close();
                before->deleteLater();
            }
            socket->setParent(m_home);
            QObject::connect(socket, &QLocalSocket::readyRead, m_home, [this, socket] { read(socket); });
            QObject::connect(socket, &QLocalSocket::disconnected, m_home, [this, socket] { close(socket); });
            // What came before that was not told of.
            read(socket);
            if (socket->state() == QLocalSocket::UnconnectedState) close(socket);
        }, Qt::QueuedConnection);
    }

    bool CoreChannel::isConnected() const {
        const std::lock_guard lock(m_mutex);
        return m_socket != nullptr;
    }

    CoreChannel::Answer CoreChannel::ask(const QByteArray &method, const QByteArray &data, std::chrono::milliseconds timeout) {
        std::unique_lock lock(m_mutex);
        if (m_socket == nullptr) return {Outcome::NotConnected, {}};
        const quint32 number = ++m_lastNumber;
        Question question;
        m_questions.insert(number, &question);
        QMetaObject::invokeMethod(m_home, [this, socket = m_socket, bytes = questionBytes(number, method, data)] {
            {
                const std::lock_guard stillInUse(m_mutex);
                if (socket != m_socket) return;
            }
            // Only this thread ever closes it.
            socket->write(bytes);
        }, Qt::QueuedConnection);

        if (question.isOver.wait_for(lock, timeout, [&] { return question.answer.has_value(); })) return *std::move(question.answer);
        m_questions.remove(number);
        return {Outcome::TimedOut, {}};
    }

    void CoreChannel::read(QLocalSocket *socket) {
        while (socket->bytesAvailable() >= answerHeadSize) {
            const QByteArray head = socket->peek(answerHeadSize);
            const auto number = qFromLittleEndian<quint32>(head.constData());
            const bool isRefused = head.at(4) != 0;
            const qint64 size = qFromLittleEndian<quint32>(head.constData() + 5);
            if (socket->bytesAvailable() < answerHeadSize + size) return; // the rest is on its way
            socket->skip(answerHeadSize);
            Answer answer{isRefused ? Outcome::Refused : Outcome::Answered, socket->read(size)};

            const std::lock_guard lock(m_mutex);
            // Nobody waits for one that comes too late.
            if (Question *question = m_questions.take(number)) {
                question->answer = std::move(answer);
                question->isOver.notify_one();
            }
        }
    }

    void CoreChannel::close(QLocalSocket *socket) {
        const std::lock_guard lock(m_mutex);
        if (socket != m_socket) return;
        m_socket = nullptr;
        giveUpAll();
        socket->deleteLater();
    }

    void CoreChannel::giveUpAll() {
        for (Question *question : std::as_const(m_questions)) {
            question->answer = {Outcome::Lost, {}};
            question->isOver.notify_one();
        }
        m_questions.clear();
    }
}
