// FenOsa · 2026-12-23 · GPL-3.0
#include "include/startup/FolderLock.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <QFile>

#include <cerrno>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Fenosa {
    namespace {
        // Longer than any note of ours; whatever else is in the file is not read to the end.
        constexpr int kNoteLimit = 4096;

        QByteArray noteAboutUs(const QString &mode) {
            const QJsonObject note{
                {"mode", mode},
                {"pid", QCoreApplication::applicationPid()},
                {"started", QDateTime::currentSecsSinceEpoch()},
            };
            return QJsonDocument(note).toJson(QJsonDocument::Compact);
        }

        QByteArray readNote(const QString &path) {
#ifdef Q_OS_WIN
            // QFile would not let the owner keep the file open for writing.
            const auto native = QDir::toNativeSeparators(path).toStdWString();
            const auto file = CreateFileW(native.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                          FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return {};
            char text[kNoteLimit];
            DWORD length = 0;
            if (!ReadFile(file, text, sizeof(text), &length, nullptr)) length = 0;
            CloseHandle(file);
            return {text, qsizetype(length)};
#else
            // Anything else under this name, such as a pipe, could keep us waiting.
            if (!QFileInfo(path).isFile()) return {};
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.read(kNoteLimit) : QByteArray();
#endif
        }
    } // namespace

    QString FolderLock::Owner::text() const {
        QStringList known;
        if (pid > 0) known << QStringLiteral("PID %1").arg(pid);
        if (since > 0) known << QDateTime::fromSecsSinceEpoch(since).toString(QStringLiteral("'since' yyyy-MM-dd HH:mm:ss"));
        const auto name = mode.isEmpty() ? QStringLiteral("another FenOsa") : mode;
        return known.isEmpty() ? name : QStringLiteral("%1 (%2)").arg(name, known.join(QStringLiteral(", ")));
    }

    QString FolderLock::path(const QString &config) {
        return QDir(config).absoluteFilePath(QStringLiteral(".lock"));
    }

    FolderLock::Owner FolderLock::owner(const QString &config) {
        const auto note = QJsonDocument::fromJson(readNote(path(config)).trimmed()).object();
        return {note["mode"].toString(), note["pid"].toInteger(), note["started"].toInteger()};
    }

#ifdef Q_OS_WIN
    FolderLock::Result FolderLock::take(const QString &config, const QString &mode) {
        release();
        const auto shown = QDir::toNativeSeparators(path(config));
        const auto failure = [&](const char *what) {
            const auto code = GetLastError();
            m_problem = QStringLiteral("could not %1 %2: Windows error %3").arg(QLatin1StringView(what), shown).arg(code);
        };
        // Others may read, so they can tell who owns the folder; a second owner wants to write and is refused.
        const auto file = CreateFileW(shown.toStdWString().c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_SHARING_VIOLATION) return Result::Busy;
            failure("open");
            return Result::Failed;
        }
        m_file = reinterpret_cast<qintptr>(file);
        const auto note = noteAboutUs(mode);
        DWORD written = 0;
        if (!SetEndOfFile(file) || !WriteFile(file, note.constData(), DWORD(note.size()), &written, nullptr)) failure("write to");
        return Result::Taken;
    }

    void FolderLock::release() {
        m_problem.clear();
        if (held()) CloseHandle(reinterpret_cast<HANDLE>(m_file));
        m_file = kNone;
    }
#else
    FolderLock::Result FolderLock::take(const QString &config, const QString &mode) {
        release();
        const auto shown = path(config);
        const auto failure = [&](const char *what, const QString &why) {
            m_problem = QStringLiteral("could not %1 %2: %3").arg(QLatin1StringView(what), shown, why);
        };
        // The folder may belong to someone else, who could have put a link or a pipe here to have us empty another file or hang.
        const int file = ::open(QFile::encodeName(shown).constData(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600);
        if (file < 0) {
            failure("open", errno == ELOOP ? QStringLiteral("it is a symbolic link") : qt_error_string());
            return Result::Failed;
        }
        m_file = file;
        struct stat about{};
        if (::fstat(file, &about) != 0 || !S_ISREG(about.st_mode) || about.st_nlink != 1) {
            release();
            failure("open", QStringLiteral("it is not a regular file with a single link"));
            return Result::Failed;
        }
        if (::flock(file, LOCK_EX | LOCK_NB) != 0) {
            const int error = errno;
            release();
            if (error == EWOULDBLOCK) return Result::Busy;
            failure("lock", qt_error_string(error));
            return Result::Failed;
        }
        // The old note goes first: a longer one would leave its tail behind.
        const auto note = noteAboutUs(mode);
        if (::ftruncate(file, 0) != 0 || ::pwrite(file, note.constData(), size_t(note.size()), 0) != note.size()) {
            failure("write to", qt_error_string());
        }
        return Result::Taken;
    }

    void FolderLock::release() {
        m_problem.clear();
        if (held()) ::close(int(m_file)); // drops the lock too: nobody shares the descriptor
        m_file = kNone;
    }
#endif
} // namespace Fenosa
