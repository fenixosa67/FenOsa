// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/Overlay.hpp"

#include "include/base/Log.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QStringConverter>

#include <algorithm>
#include <cerrno>
#include <cstring>

#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#elif defined(Q_OS_WIN)
#include <io.h>
#endif

namespace RemoteApi {
    namespace {
        constexpr qint64 largestKeyFile = 4096;

        QString systemErrorText(int code) { return QString::fromLocal8Bit(std::strerror(code)); }

        KeyFile unusableKeyFile(const QString &why) { return {.key = {}, .error = why}; }

        // The file as PowerShell writes it is UTF-16 with a mark in front, and other editors put a mark before UTF-8.
        QByteArray keyInFile(const QByteArray &content) {
            const auto marked = QStringConverter::encodingForData(content);
            if (!marked) return KeyFromText(QString::fromUtf8(content));
            QStringDecoder decoder(*marked);
            const QString text = decoder.decode(content);
            return decoder.hasError() ? QByteArray() : KeyFromText(text);
        }

        // What a first start leaves when the power fails: nothing at all, or zeros where the disk never got the text.
        bool isBlankKeyFile(const QByteArray &content) {
            return std::all_of(content.begin(), content.end(), [](char c) { return c == '\0' || c == ' ' || (c >= '\t' && c <= '\r'); });
        }

        // Fails when there already is a file with the new name.
        QString renameKeyFile(const QString &from, const QString &to) {
            QFile file(from);
            return file.rename(to) ? QString() : file.errorString();
        }

        // ---- What the systems do differently ----

#ifdef Q_OS_UNIX
        // The file is opened first and looked at afterwards, so nobody can put another one in its place in between.
        class OpenedKeyFile {
        public:
            explicit OpenedKeyFile(const QString &path) : path(path) {
                const auto name = QFile::encodeName(path);
                // O_NONBLOCK: a pipe would keep us waiting for its other end. O_NOFOLLOW: to know that it is a link.
                constexpr int flags = O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC;
                int descriptor = ::open(name.constData(), flags | O_NOFOLLOW);
                if (descriptor < 0 && (errno == ELOOP || errno == EMLINK)) {
                    linked = true;
                    descriptor = ::open(name.constData(), flags);
                }
                if (descriptor < 0) {
                    missing = errno == ENOENT;
                    problem = missing ? QStringLiteral("it does not exist") : QStringLiteral("it cannot be read: %1").arg(systemErrorText(errno));
                    return;
                }
                if (::fstat(descriptor, &info) != 0 || !S_ISREG(info.st_mode)) {
                    ::close(descriptor);
                    problem = QStringLiteral("it is not a regular file");
                    return;
                }
                ::fcntl(descriptor, F_SETFL, ::fcntl(descriptor, F_GETFL) & ~O_NONBLOCK);
                if (!file.open(descriptor, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
                    ::close(descriptor);
                    problem = QStringLiteral("it cannot be read: %1").arg(file.errorString());
                }
            }

            [[nodiscard]] bool isOurs() const { return !linked && info.st_uid == ::geteuid(); }

            // Only while the name still belongs to the file that was read.
            bool remove() {
                const auto name = QFile::encodeName(path);
                struct stat now {};
                const bool same = ::lstat(name.constData(), &now) == 0 && S_ISREG(now.st_mode) && now.st_dev == info.st_dev
                                  && now.st_ino == info.st_ino;
                file.close();
                return same && ::unlink(name.constData()) == 0;
            }

            // Tells the user about a key that others can read. mayClose: it is FenOsa's own file, so FenOsa may put that right.
            void checkMode(bool mayClose) {
                if ((info.st_mode & 077) == 0) return;
                const auto mode = QStringLiteral("%1").arg(static_cast<uint>(info.st_mode & 0777), 4, 8, QLatin1Char('0'));
                if (!mayClose || !isOurs()) {
                    LOG_WARN(QStringLiteral("[API] The key file %1 is open to other users (mode %2); make it owner-only (chmod 600).")
                                 .arg(path, mode));
                } else if (::fchmod(file.handle(), 0600) == 0) {
                    LOG_WARN(QStringLiteral("[API] The key file %1 was open to other users (mode %2); it is owner-only (0600) now.")
                                 .arg(path, mode));
                } else {
                    LOG_WARN(QStringLiteral("[API] The key file %1 is open to other users (mode %2) and could not be made owner-only: %3")
                                 .arg(path, mode, systemErrorText(errno)));
                }
            }

            QString path;
            QFile file;
            QString problem; // why it is not open
            bool missing = false;

        private:
            bool linked = false;
            struct stat info {};
        };

        // For the owner alone from the first moment on: who opens a file while he may can read it for as long as he likes.
        // Returns what went wrong.
        QString openNewKeyFile(QFile &file) {
            const auto name = QFile::encodeName(file.fileName());
            const auto create = [&name] { return ::open(name.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600); };
            int descriptor = create();
            // Left by a crash of a process with the same number, as in a container. No other FenOsa uses this folder now.
            if (descriptor < 0 && errno == EEXIST && ::unlink(name.constData()) == 0) descriptor = create();
            if (descriptor < 0) return QStringLiteral("it cannot be created: %1").arg(systemErrorText(errno));
            if (file.open(descriptor, QIODevice::WriteOnly, QFileDevice::AutoCloseHandle)) return {};
            ::close(descriptor);
            return QStringLiteral("it cannot be written: %1").arg(file.errorString());
        }

        int syncKeyFile(const QFile &file) { return ::fsync(file.handle()) == 0 ? 0 : errno; }

        // Gives the finished file its name, but never takes the name from another file. Returns what went wrong.
        QString placeKeyFile(const QString &from, const QString &path) {
            const auto name = QFile::encodeName(from);
            if (::link(name.constData(), QFile::encodeName(path).constData()) == 0) {
                ::unlink(name.constData());
                // So that the name is on the disk too. If that fails, the worst is a new key after a power failure.
                const int folder = ::open(QFile::encodeName(QFileInfo(path).absolutePath()).constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
                if (folder >= 0) {
                    ::fsync(folder);
                    ::close(folder);
                }
                return {};
            }
            const int error = errno;
            const bool noLinks = error == EPERM || error == EOPNOTSUPP || error == ENOTSUP || error == ENOSYS; // FAT, some network drives
            return noLinks ? renameKeyFile(from, path) : systemErrorText(error);
        }
#else
        class OpenedKeyFile {
        public:
            explicit OpenedKeyFile(const QString &path) : file(path), info(path) {
                if (!info.exists()) {
                    missing = true;
                    problem = QStringLiteral("it does not exist");
                } else if (!info.isFile()) {
                    problem = QStringLiteral("it is not a regular file");
                } else if (!file.open(QIODevice::ReadOnly)) {
                    problem = QStringLiteral("it cannot be read: %1").arg(file.errorString());
                }
            }

            [[nodiscard]] bool isOurs() const { return !info.isSymLink(); }

            bool remove() {
                file.close();
                return file.remove();
            }

            void checkMode(bool) {} // the folder of the user's data is closed to others

            QFile file;
            QString problem;
            bool missing = false;

        private:
            QFileInfo info;
        };

        QString openNewKeyFile(QFile &file) {
            constexpr auto mode = QIODevice::WriteOnly | QIODevice::NewOnly;
            bool opened = file.open(mode);
            if (!opened && file.exists() && file.remove()) opened = file.open(mode); // left by a crash
            if (!opened) return QStringLiteral("it cannot be created: %1").arg(file.errorString());
            if (file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) return {};
            return QStringLiteral("it cannot be written: %1").arg(file.errorString());
        }

        int syncKeyFile(const QFile &file) {
#ifdef Q_OS_WIN
            return ::_commit(file.handle()) == 0 ? 0 : errno;
#else
            Q_UNUSED(file)
            return 0;
#endif
        }

        QString placeKeyFile(const QString &from, const QString &path) { return renameKeyFile(from, path); }
#endif

        // ---- Making the file ----

        // Returns what went wrong.
        QString writeNewKeyFile(const QString &path, const QByteArray &key) {
            const auto line = KeyToText(key).toLatin1() + '\n';
            QFile file(path);
            if (auto problem = openNewKeyFile(file); !problem.isEmpty()) return problem;
            if (file.write(line) != line.size() || !file.flush()) return QStringLiteral("it cannot be written: %1").arg(file.errorString());
            const int error = syncKeyFile(file);
            return error == 0 ? QString() : QStringLiteral("it cannot be written to disk: %1").arg(systemErrorText(error));
        }

        // Under another name first, so that there is never a file with half a key.
        KeyFile createKeyFile(const QString &path) {
            const auto unfinished = path + QStringLiteral(".tmp-") + QString::number(QCoreApplication::applicationPid());
            const auto key = GenerateKey();
            auto problem = writeNewKeyFile(unfinished, key);
            if (problem.isEmpty()) {
                if (const auto why = placeKeyFile(unfinished, path); !why.isEmpty()) problem = QStringLiteral("it cannot be created: %1").arg(why);
            }
            if (!problem.isEmpty()) {
                QFile::remove(unfinished);
                return unusableKeyFile(problem);
            }
            return {.key = key, .error = {}, .created = true};
        }
    }

    KeyFile LoadKeyFile(const QString &path, bool createIfMissing) {
        OpenedKeyFile opened(path);
        if (opened.missing && createIfMissing) return createKeyFile(path);
        if (!opened.problem.isEmpty()) return unusableKeyFile(opened.problem);

        const auto content = opened.file.read(largestKeyFile + 1);
        if (content.size() > largestKeyFile) return unusableKeyFile(QStringLiteral("it is larger than 4 KiB, so it is not a key file"));
        if (const auto key = keyInFile(content); !key.isEmpty()) {
            opened.checkMode(createIfMissing);
            return {.key = key, .error = {}};
        }

        const bool readWhole = opened.file.error() == QFileDevice::NoError;
        if (createIfMissing && readWhole && isBlankKeyFile(content) && opened.isOurs() && opened.remove()) {
            auto made = createKeyFile(path);
            made.replaced = made.created;
            return made;
        }
        return unusableKeyFile(QStringLiteral("it does not hold a FenOsa API key"));
    }
}
