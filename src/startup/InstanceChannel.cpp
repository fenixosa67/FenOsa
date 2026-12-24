// FenOsa · 2026-12-22 · GPL-3.0
#include "include/startup/InstanceChannel.h"

#include <QByteArray>
#include <QDeadlineTimer>
#include <QLocalSocket>
#include <QLoggingCategory>
#include <QPointer>

#include <memory>
#include <utility>

namespace Fenosa {
    namespace {
        Q_LOGGING_CATEGORY(channel, "fenosa.instance", QtInfoMsg)

        constexpr int kConnectMs = 250;
        constexpr int kWriteMs = 3000;

        struct Visit {
            QByteArray unread;
            qsizetype total = 0;
            QStringList lines;
            bool telling = false;
            bool over = false;

            // Moves the complete lines out of the unread bytes; at the end also the last one, which needs no line break.
            void split() {
                qsizetype from = 0;
                for (auto end = unread.indexOf('\n'); end >= 0; end = unread.indexOf('\n', from)) {
                    lines << QString::fromUtf8(QByteArrayView(unread).sliced(from, end - from)).trimmed();
                    from = end + 1;
                }
                unread.remove(0, from);
                if (over) lines << QString::fromUtf8(std::exchange(unread, {})).trimmed();
                lines.removeAll(QString());
            }
        };
    } // namespace

    InstanceChannel::InstanceChannel(const QString &name, QLocalServer::SocketOptions access, QObject *parent)
        : QObject(parent), m_name(name) {
        m_server.setSocketOptions(access);
        connect(&m_server, &QLocalServer::newConnection, this, [this] {
            while (auto *visitor = m_server.nextPendingConnection()) welcome(visitor);
        });
    }

    bool InstanceChannel::open() {
        return m_server.listen(m_name);
    }

    void InstanceChannel::close() {
        if (!m_server.isListening()) return;
        m_server.close();
        QLocalServer::removeServer(m_name);
    }

    void InstanceChannel::welcome(QLocalSocket *visitor) {
        const auto visit = std::make_shared<Visit>();
        const auto listen = [this, visitor, visit] {
            if (visit->total <= kLimit) {
                const auto part = visitor->read(kLimit + 1 - visit->total);
                visit->total += part.size();
                visit->unread += part;
            }
            if (visit->total > kLimit) {
                visit->unread.clear();
                if (visitor->state() != QLocalSocket::UnconnectedState) {
                    qCWarning(channel) << "Another copy sent too much and was cut off";
                    visitor->abort();
                }
            }
            visit->split();
            // A listener may open a dialog or end the visit, and either brings us here again. The first call tells the lines, in order.
            if (visit->telling) return;
            visit->telling = true;
            const QPointer<QLocalSocket> exists(visitor);
            while (exists && !visit->lines.isEmpty()) emit lineReceived(visitor, visit->lines.takeFirst());
            visit->telling = false;
            if (exists && visit->over) visitor->deleteLater();
        };
        const auto leave = [visit, listen] {
            visit->over = true;
            listen();
        };
        connect(visitor, &QLocalSocket::readyRead, this, listen);
        connect(visitor, &QLocalSocket::disconnected, this, leave);
        emit visited(visitor);
        // What came along with the connection is not announced again, and neither is a visitor that has already left.
        if (visitor->state() == QLocalSocket::UnconnectedState) leave();
        else listen();
    }

    bool InstanceChannel::send(const QString &name, const QStringList &lines, const Trust &trust) {
        QLocalSocket socket;
        socket.connectToServer(name);
        if (!socket.waitForConnected(kConnectMs)) return false;
        if (trust && !trust(socket.socketDescriptor())) {
            socket.abort();
            return false;
        }
        if (!lines.isEmpty()) {
            socket.write(lines.join(u'\n').toUtf8() + '\n');
            const QDeadlineTimer deadline(kWriteMs);
            while (socket.bytesToWrite() > 0 && !deadline.hasExpired()) {
                if (!socket.waitForBytesWritten(int(deadline.remainingTime()))) break;
            }
            if (socket.bytesToWrite() > 0) qCWarning(channel) << "The other copy did not take the whole message:" << socket.errorString();
        }
        socket.disconnectFromServer();
        return true;
    }
} // namespace Fenosa
