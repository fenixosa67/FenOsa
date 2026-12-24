// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/ServiceManager.hpp"

#include "include/base/Log.h"

#include <QSet>
#include <QThread>

#include <cerrno>
#include <cstddef>
#include <cstring>
#include <ctime>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

// The protocol of sd_notify(3), so that FenOsa does not need libsystemd.
namespace Sys::ServiceManager {
    namespace {
        // These states have to arrive, so a full queue is tried again. Anything else comes again anyway.
        enum class Importance { MustArrive, MayGetLost };

        constexpr int triesAgain = 3;
        constexpr unsigned long queuePauseMs = 10;

        void warnOnce(const QString &about, const QString &message) {
            static QSet<QString> told;
            if (told.contains(about)) return;
            told.insert(about);
            LOG_WARN(QStringLiteral("sd_notify: ") + message);
        }

        QString errnoText(int code) {
            return QString::fromLocal8Bit(std::strerror(code));
        }

        // The socket that NOTIFY_SOCKET names. There is none without the variable, or when it is of no use.
        class ManagerSocket {
        public:
            static const ManagerSocket &instance() {
                static const ManagerSocket only(qgetenv("NOTIFY_SOCKET"));
                return only;
            }

            [[nodiscard]] bool isOpen() const { return m_descriptor >= 0; }
            void send(const QByteArray &message, Importance importance) const;

        private:
            explicit ManagerSocket(const QByteArray &name) {
                if (name.isEmpty() || !setAddress(name)) return;
                m_descriptor = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
                if (!isOpen()) warnOnce(QStringLiteral("socket"), QStringLiteral("could not create the notify socket: %1").arg(errnoText(errno)));
            }

            bool setAddress(const QByteArray &name);
            // 0, or what errno said.
            [[nodiscard]] int trySend(const QByteArray &message) const {
                const auto *address = reinterpret_cast<const sockaddr *>(&m_address);
                const auto sent = ::sendto(m_descriptor, message.constData(), size_t(message.size()), MSG_NOSIGNAL | MSG_DONTWAIT, address, m_length);
                return sent >= 0 ? 0 : errno;
            }

            int m_descriptor = -1;
            sockaddr_un m_address{};
            socklen_t m_length = 0;
        };

        bool ManagerSocket::setAddress(const QByteArray &name) {
            const bool isAbstract = name.startsWith('@');
            if (!isAbstract && !name.startsWith('/')) {
                warnOnce(QStringLiteral("address"),
                         QStringLiteral("NOTIFY_SOCKET=%1 is not supported (only /path and @abstract); readiness is not reported")
                             .arg(QString::fromLocal8Bit(name)));
                return false;
            }
            // A path ends with a zero. An abstract name starts with one instead of the @, and ends where the length says: one more
            // byte would be the name of another socket.
            const size_t length = size_t(name.size()) + (isAbstract ? 0 : 1);
            if (length > sizeof(m_address.sun_path)) {
                warnOnce(QStringLiteral("address"), QStringLiteral("NOTIFY_SOCKET is too long; readiness is not reported"));
                return false;
            }
            m_address.sun_family = AF_UNIX;
            std::memcpy(m_address.sun_path, name.constData(), size_t(name.size()));
            if (isAbstract) m_address.sun_path[0] = '\0';
            m_length = socklen_t(offsetof(sockaddr_un, sun_path) + length);
            return true;
        }

        void ManagerSocket::send(const QByteArray &message, Importance importance) const {
            if (!isOpen()) return;
            int error = trySend(message);
            for (int left = triesAgain; error != 0 && left > 0; --left) {
                const bool queueIsFull = error == EAGAIN && importance == Importance::MustArrive;
                if (error != EINTR && !queueIsFull) break;
                if (queueIsFull) QThread::msleep(queuePauseMs);
                error = trySend(message);
            }
            if (error == 0) return;
            const auto state = QString::fromLatin1(message.first(message.indexOf('=')));
            warnOnce(QStringLiteral("%1 %2").arg(state).arg(error), QStringLiteral("could not send %1: %2").arg(state, errnoText(error)));
        }

        // Every line of a message is a variable of its own.
        QByteArray statusLine(QString status) {
            status.replace(u'\r', u' ').replace(u'\n', u' ');
            return "STATUS=" + status.toUtf8();
        }

        void tell(const QByteArray &message, Importance importance) {
            ManagerSocket::instance().send(message, importance);
        }

        // systemd compares it with the same clock on its side.
        qint64 monotonicUsec() {
            timespec now{};
            return ::clock_gettime(CLOCK_MONOTONIC, &now) == 0 ? qint64(now.tv_sec) * 1'000'000 + qint64(now.tv_nsec) / 1'000 : 0;
        }
    }

    bool NotifyEnabled() {
        return ManagerSocket::instance().isOpen();
    }

    void NotifyReady(const QString &status) {
        tell("READY=1\n" + statusLine(status), Importance::MustArrive);
    }

    void NotifyStatus(const QString &status) {
        tell(statusLine(status), Importance::MayGetLost);
    }

    void NotifyStopping(const QString &status) {
        tell("STOPPING=1\n" + statusLine(status), Importance::MustArrive);
    }

    void NotifyReloading(const QString &status) {
        const qint64 now = monotonicUsec();
        const QByteArray since = now > 0 ? "MONOTONIC_USEC=" + QByteArray::number(now) + '\n' : QByteArray();
        tell("RELOADING=1\n" + since + statusLine(status), Importance::MustArrive);
    }

    void NotifyExtendTimeout(qint64 usec) {
        if (usec > 0) tell("EXTEND_TIMEOUT_USEC=" + QByteArray::number(usec), Importance::MayGetLost);
    }

    void NotifyWatchdog() {
        tell("WATCHDOG=1", Importance::MayGetLost);
    }

    qint64 WatchdogUsec() {
        const qint64 period = qEnvironmentVariable("WATCHDOG_USEC").trimmed().toLongLong();
        if (period <= 0) return 0;
        // Of a unit further up, whose variables came down to us. Its manager does not want to hear from this process.
        const QString meant = qEnvironmentVariable("WATCHDOG_PID").trimmed();
        if (meant.isEmpty() || meant.toLongLong() == qint64(::getpid())) return period;
        warnOnce(QStringLiteral("watchdog pid"),
                 QStringLiteral("WATCHDOG_PID=%1 is not this process; the systemd watchdog is not fed").arg(meant));
        return 0;
    }
}
