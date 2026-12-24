// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/InstanceName.h"

#include "include/base/Log.h"

#include <QCryptographicHash>
#include <QFile>

#ifndef Q_OS_WIN
#include <cerrno>
#include <cstring>

#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Headless {
    InstanceName::InstanceName(const QDir &dataFolder, Purpose purpose) : m_dataFolder(dataFolder), m_purpose(purpose) {}

    QString InstanceName::hash() const {
        return QString::fromLatin1(QCryptographicHash::hash(m_dataFolder.absolutePath().toUtf8(), QCryptographicHash::Md5).toHex());
    }

    QStringList InstanceName::all() const {
        QStringList names{usual(), spare()};
        names.removeAll(QString());
        names.removeDuplicates();
        return names;
    }

#ifdef Q_OS_WIN
    QString InstanceName::usual() const {
        return QStringLiteral("fenosa-headless-") + hash();
    }

    QString InstanceName::spare() const {
        return {};
    }

    QString InstanceName::places(QString *) const {
        return usual();
    }
#else
    namespace {
        // The address of a socket holds 104 bytes on macOS and 108 on Linux.
        constexpr qsizetype longestSocketPath = 99;

        QString lastError() {
            return QString::fromLocal8Bit(std::strerror(errno));
        }

        QByteArray privatePath() {
            if (::geteuid() != 0) return "/tmp/fenosa-" + QByteArray::number(qulonglong(::geteuid()));
            // Only root can write to these, so nobody can have created ours beforehand.
#ifndef Q_OS_MACOS
            struct stat run{};
            if (::stat("/run", &run) == 0 && S_ISDIR(run.st_mode)) return "/run/fenosa";
#endif
            return "/var/run/fenosa";
        }

        // That of root may be open for reading: HostPresence and systemd (RuntimeDirectory=) use it, too.
        QString mistrust(const struct stat &folder) {
            if (S_ISLNK(folder.st_mode)) return QStringLiteral("it is a symbolic link");
            if (!S_ISDIR(folder.st_mode)) return QStringLiteral("it is not a directory");
            if (folder.st_uid != ::geteuid()) return QStringLiteral("it belongs to uid %1").arg(qulonglong(folder.st_uid));
            const bool root = ::geteuid() == 0;
            const mode_t forbidden = root ? S_IWGRP | S_IWOTH : S_IRWXG | S_IRWXO;
            if ((folder.st_mode & forbidden) == 0) return {};
            return QStringLiteral("its mode is %1, not %2")
                .arg(QString::number(folder.st_mode & 0777, 8).rightJustified(4, QLatin1Char('0')),
                     root ? QStringLiteral("0755 or stricter") : QStringLiteral("0700"));
        }

        bool somethingIsAt(const QString &path) {
            struct stat found{};
            return ::lstat(QFile::encodeName(path).constData(), &found) == 0;
        }
    } // namespace

    PrivateFolder PrivateFolder::find(bool create) {
        const auto path = privatePath();
        PrivateFolder folder{QFile::decodeName(path), {}};
        if (create && ::mkdir(path.constData(), S_IRWXU) != 0 && errno != EEXIST) {
            folder.problem = lastError();
            return folder;
        }
        struct stat found{};
        if (::lstat(path.constData(), &found) == 0) {
            folder.problem = mistrust(found);
        } else if (create || errno != ENOENT) {
            folder.problem = lastError();
        }
        return folder;
    }

    QString InstanceName::inPrivateFolder(const QString &remedy) const {
        const bool listens = m_purpose == Purpose::Listen;
        const auto folder = PrivateFolder::find(listens);
        if (folder.problem.isEmpty()) return folder.path + QStringLiteral("/headless-") + hash();
        if (listens) {
            LOG_ERROR(QStringLiteral("[Instance] %1 cannot hold the instance socket: %2. Have it removed%3.").arg(folder.path, folder.problem, remedy));
        }
        return {};
    }

    QString InstanceName::usual() const {
        const auto path = QDir(m_dataFolder.absoluteFilePath(QStringLiteral("config"))).absoluteFilePath(QStringLiteral(".instance"));
        if (QFile::encodeName(path).size() <= longestSocketPath) return path;
        return inPrivateFolder(QStringLiteral(", or use a shorter data dir path"));
    }

    QString InstanceName::spare() const {
        return inPrivateFolder({});
    }

    QString InstanceName::places(QString *note) const {
        const auto first = usual();
        auto names = all();
        names.removeIf([&](const QString &name) { return name != first && !somethingIsAt(name); });
        const auto folder = PrivateFolder::find(false);
        if (!folder.problem.isEmpty()) *note = QStringLiteral("Not looking in %1: %2.").arg(folder.path, folder.problem);
        return names.isEmpty() ? QStringLiteral("its instance socket") : names.join(QStringLiteral(" or "));
    }
#endif
} // namespace Headless
