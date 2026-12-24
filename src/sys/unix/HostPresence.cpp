// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/HostPresence.hpp"

#include "include/base/Log.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThread>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <utility>

// The sign is headless.lock with an exclusive lock on it. The file stays when the process is gone; only the lock counts.

namespace Sys::HostPresence {
    namespace {
        QString reasonOf(int code) { return QString::fromLocal8Bit(std::strerror(code)); }

        QString folderOfRoot() {
#ifdef Q_OS_LINUX
            return QStringLiteral("/run/fenosa");
#else
            return QStringLiteral("/var/run/fenosa");
#endif
        }

        QString folderOfUser() {
            const auto runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
            return QDir::isAbsolutePath(runtime) ? QDir(runtime).absoluteFilePath(QStringLiteral("fenosa")) : QString();
        }

        QString signIn(const QString &folder) { return QDir(folder).absoluteFilePath(QStringLiteral("headless.lock")); }

        // An open file or folder that an exec of another program does not inherit. Never follows a symbolic link.
        class Descriptor {
        public:
            Descriptor(const QString &path, int flags, mode_t mode = 0)
                : m_fd(::open(QFile::encodeName(path).constData(), flags | O_CLOEXEC | O_NOFOLLOW, mode)), m_error(m_fd < 0 ? errno : 0) {
                if (m_fd >= 0 && ::fstat(m_fd, &m_about) != 0) m_about = {};
            }
            ~Descriptor() {
                if (m_fd >= 0) ::close(m_fd);
            }
            Descriptor(const Descriptor &) = delete;
            Descriptor &operator=(const Descriptor &) = delete;

            [[nodiscard]] bool isOpen() const { return m_fd >= 0; }
            [[nodiscard]] int error() const { return m_error; }
            [[nodiscard]] int fd() const { return m_fd; }
            [[nodiscard]] const struct stat &about() const { return m_about; }
            [[nodiscard]] mode_t rights() const { return m_about.st_mode & 07777; }
            int keepForever() { return std::exchange(m_fd, -1); }

            // 0, or why the lock was not given.
            [[nodiscard]] int lock(int kind) const {
                while (::flock(m_fd, kind | LOCK_NB) != 0) {
                    if (errno != EINTR) return errno;
                }
                return 0;
            }

            [[nodiscard]] QByteArray read(qsizetype most) const {
                QByteArray text(most, '\0');
                qsizetype have = 0;
                while (have < most) {
                    const auto got = ::pread(m_fd, text.data() + have, size_t(most - have), off_t(have));
                    if (got < 0 && errno == EINTR) continue;
                    if (got <= 0) break;
                    have += got;
                }
                return text.first(have);
            }

            [[nodiscard]] bool replaceWith(const QByteArray &text) const {
                if (::ftruncate(m_fd, 0) != 0) return false;
                for (qsizetype done = 0; done < text.size();) {
                    const auto put = ::pwrite(m_fd, text.constData() + done, size_t(text.size() - done), off_t(done));
                    if (put < 0 && errno == EINTR) continue;
                    if (put <= 0) return false;
                    done += put;
                }
                return true;
            }

        private:
            int m_fd;
            int m_error;
            struct stat m_about{};
        };

        Holder holderIn(const Descriptor &sign) { return Holder::fromJson(sign.read(4096)); }

        std::optional<Holder> lookIn(const QString &folder) {
            const Descriptor sign(signIn(folder), O_RDONLY | O_NONBLOCK);
            if (!sign.isOpen() || !S_ISREG(sign.about().st_mode)) return {};
            // Whoever gets even a shared lock knows that nobody holds the exclusive one. Closing the file gives it back.
            if (sign.lock(LOCK_SH) != EWOULDBLOCK) return {};
            const auto holder = holderIn(sign);
            if (holder.pid == QCoreApplication::applicationPid()) return {};
            return holder;
        }

        // Older versions closed the folder to other users, and then their apps with a window could not see the sign.
        void openRootFolder(const QString &path) {
            const Descriptor folder(path, O_RDONLY | O_DIRECTORY);
            if (!folder.isOpen() || !S_ISDIR(folder.about().st_mode) || folder.about().st_uid != 0 || folder.rights() == 0755) return;
            const auto before = QStringLiteral("%1").arg(uint(folder.rights()), 4, 8, QChar(u'0'));
            if (::fchmod(folder.fd(), 0755) == 0) {
                LOG_INFO(QStringLiteral("host presence: changed the mode of %1 from %2 to 0755").arg(path, before));
                return;
            }
            const int code = errno;
            LOG_WARN(QStringLiteral("host presence: could not change the mode of %1 from %2 to 0755: %3; a GUI running as another user may not see "
                                    "this instance")
                         .arg(path, before, reasonOf(code)));
        }

        bool prepareFolder(const QString &path) {
            const auto native = QFile::encodeName(path);
            if (::mkdir(native.constData(), 0755) == 0) {
                ::chmod(native.constData(), 0755); // whatever the umask took away
                return true;
            }
            const int code = errno;
            if (code == EEXIST && QFileInfo(path).isDir()) {
                if (::geteuid() == 0) openRootFolder(path);
                return true;
            }
            LOG_WARN(QStringLiteral("host presence: could not create %1: %2; a GUI on this computer cannot see this instance")
                         .arg(path, code == EEXIST ? QStringLiteral("it is not a directory") : reasonOf(code)));
            return false;
        }

        // Somebody who only looks at the sign holds it for a moment, so one refusal is not an answer yet.
        int lockForGood(const Descriptor &sign) {
            int refused = sign.lock(LOCK_EX);
            for (int again = 0; again < 3 && refused == EWOULDBLOCK; ++again) {
                QThread::msleep(50);
                refused = sign.lock(LOCK_EX);
            }
            return refused;
        }

        bool putUp(Descriptor &sign, const QString &path, const QString &dataDir) {
            const auto cannotOpen = QStringLiteral("host presence: could not open %1: %2");
            if (!sign.isOpen()) {
                LOG_WARN(cannotOpen.arg(path, sign.error() == ELOOP ? QStringLiteral("it is a symbolic link") : reasonOf(sign.error())));
                return false;
            }
            // A second name of the file could be some other file that must not be written over.
            if (!S_ISREG(sign.about().st_mode) || sign.about().st_nlink != 1) {
                LOG_WARN(cannotOpen.arg(path, QStringLiteral("it is not a regular file with a single link")));
                return false;
            }
            const int refused = lockForGood(sign);
            if (refused == EWOULDBLOCK) {
                LOG_WARN(QStringLiteral("host presence: another headless FenOsa (%1) already publishes %2; a GUI on this computer sees that one, not "
                                        "this one")
                             .arg(holderIn(sign).named(), path));
                return false;
            }
            if (refused != 0) {
                LOG_WARN(QStringLiteral("host presence: could not lock %1: %2").arg(path, reasonOf(refused)));
                return false;
            }
            if (sign.about().st_uid == ::geteuid() && sign.rights() != 0644) ::fchmod(sign.fd(), 0644);
            if (!sign.replaceWith(Holder::self(dataDir).toJson())) {
                // Not the end: the lock says enough, only the PID stays unknown.
                LOG_WARN(QStringLiteral("host presence: could not write %1: %2").arg(path, reasonOf(errno)));
            }
            LOG_INFO(QStringLiteral("host presence: published in %1").arg(path));
            return true;
        }
    }

    bool Publish(const QString &dataDir) {
        static int lockedFile = -1; // never closed: the end of the process, or an exec in its place, takes the sign down
        if (lockedFile >= 0) return true;

        const auto folder = ::geteuid() == 0 ? folderOfRoot() : folderOfUser();
        if (folder.isEmpty()) {
            LOG_WARN("host presence: not published (not root and XDG_RUNTIME_DIR is not set); a GUI on this computer cannot see this instance");
            return false;
        }
        if (!prepareFolder(folder)) return false;

        const auto path = signIn(folder);
        Descriptor sign(path, O_RDWR | O_CREAT | O_NONBLOCK, 0644);
        if (!putUp(sign, path, dataDir)) return false;
        lockedFile = sign.keepForever();
        return true;
    }

    std::optional<Holder> OtherHeadless() {
        if (auto holder = lookIn(folderOfRoot())) return holder;
        const auto own = folderOfUser();
        return own.isEmpty() ? std::nullopt : lookIn(own);
    }
}
