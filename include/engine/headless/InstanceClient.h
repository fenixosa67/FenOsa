// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QDeadlineTimer>
#include <QDir>
#include <QString>

#include <optional>

class QLocalSocket;

namespace Headless {
    // Asks the program without a window that works on a data folder; answerVisitors() is the other end. Waits for the answer.
    class InstanceClient {
    public:
        // The time is for the whole question, however many names there are to try.
        InstanceClient(const QDir &dataFolder, int timeoutMs) : m_dataFolder(dataFolder), m_timeoutMs(timeoutMs) {}

        // One line. False: nobody has answered whom we could trust.
        bool ask(const QByteArray &question);
        [[nodiscard]] const QByteArray &answer() const { return m_answer; }
        // The name that has answered.
        [[nodiscard]] const QString &name() const { return m_name; }

        // Somebody is there, but Windows does not let this account in. The log says what helps.
        [[nodiscard]] bool isLockedOut() const { return m_lockedOut; }
        // The one who has answered talks only to administrators.
        [[nodiscard]] bool isForbidden() const;

        // Its process, 0 when something else has answered, or nothing when nobody has. asker: for the log of the other side.
        static std::optional<qint64> processOf(const QDir &dataFolder, const QString &asker, int timeoutMs);

    private:
        bool askOne(const QString &name, const QByteArray &question);
        void explainRefusal(const QLocalSocket &socket, const QString &name);
        bool readAnswer(QLocalSocket &socket);
        [[nodiscard]] int timeLeft() const { return int(m_deadline.remainingTime()); }

        QDir m_dataFolder;
        int m_timeoutMs;
        QDeadlineTimer m_deadline;
        QByteArray m_answer;
        QString m_name;
        bool m_lockedOut = false;
    };
} // namespace Headless
