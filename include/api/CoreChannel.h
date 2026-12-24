// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QThread>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>

class QLocalSocket;

namespace API {
    // Questions to the core and its answers over one socket. Any number of threads can ask at the same time; the answers
    // may come in any order.
    //
    // All numbers go with the lowest byte first:
    //   question: number of the question (4 bytes), length of the method (2), method, length of the data (4), data
    //   answer: number of the question (4 bytes), 0 for success (1), length of the data (4), data
    class CoreChannel {
    public:
        enum class Outcome {
            Answered,
            Refused, // the data is the core's reason, as text
            NotConnected,
            Lost, // the connection, before the answer
            TimedOut,
        };
        struct Answer {
            Outcome outcome = Outcome::NotConnected;
            QByteArray data;
        };

        CoreChannel();
        ~CoreChannel();
        Q_DISABLE_COPY_MOVE(CoreChannel)

        // Takes the socket over, in the place of the one before. To be called in the thread that the socket belongs to.
        void use(QLocalSocket *socket);
        bool isConnected() const;

        // Waits for the answer.
        Answer ask(const QByteArray &method, const QByteArray &data, std::chrono::milliseconds timeout);

    private:
        struct Question {
            std::condition_variable isOver;
            std::optional<Answer> answer;
        };

        void read(QLocalSocket *socket);
        void close(QLocalSocket *socket); // of these two, only while it is the one in use
        void giveUpAll();

        QThread m_thread;
        QObject *m_home; // lives in that thread and owns the socket there

        mutable std::mutex m_mutex; // for all below
        QLocalSocket *m_socket = nullptr;
        quint32 m_lastNumber = 0;
        QHash<quint32, Question *> m_questions; // that somebody waits for
    };
}
