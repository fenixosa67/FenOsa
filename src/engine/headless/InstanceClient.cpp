// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/InstanceClient.h"

#include "include/base/Log.h"
#include "include/engine/headless/InstanceName.h"
#include "include/engine/headless/InstanceServer.h"
#include "include/sys/ServiceManager.hpp"

#include <QLocalSocket>

#ifndef Q_OS_WIN
#include <QFile>
#include <QFileInfo>

#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Headless {
    namespace {
        constexpr qsizetype longestAnswer = 1024 * 1024;

        void warnNotTalking(const QString &name, const QString &why) {
            LOG_WARN(QStringLiteral("[Instance] Not talking to %1: %2.").arg(name, why));
        }

#ifndef Q_OS_WIN
        // The socket in the data folder may also belong to whoever owns that folder: they control its settings anyway.
        bool isOfFolderOwner(const QString &name, uid_t owner) {
            const QFileInfo socket(name);
            if (socket.fileName() != QLatin1String(".instance")) return false;
            const auto dataFolder = QFileInfo(socket.absolutePath()).absolutePath();
            struct stat folder{};
            return ::stat(QFile::encodeName(dataFolder).constData(), &folder) == 0 && folder.st_uid == owner;
        }

        // Another user could answer with an API and a key of their own.
        bool isTrustedSocket(const QString &name) {
            struct stat socket{};
            if (::lstat(QFile::encodeName(name).constData(), &socket) != 0 || !S_ISSOCK(socket.st_mode)) return false;
            if (socket.st_uid == 0 || socket.st_uid == ::geteuid() || isOfFolderOwner(name, socket.st_uid)) return true;
            warnNotTalking(name, QStringLiteral("it belongs to uid %1, a process of another user").arg(qulonglong(socket.st_uid)));
            return false;
        }
#endif
    } // namespace

    bool InstanceClient::ask(const QByteArray &question) {
        m_deadline.setRemainingTime(m_timeoutMs);
        const auto names = InstanceName(m_dataFolder).all();
        for (const auto &name : names) {
            if (timeLeft() <= 0) break;
            if (!askOne(name, question)) continue;
            m_name = name;
            return true;
        }
        return false;
    }

    bool InstanceClient::askOne(const QString &name, const QByteArray &question) {
#ifndef Q_OS_WIN
        if (!isTrustedSocket(name)) return false;
#endif
        QLocalSocket socket;
        socket.connectToServer(name);
        if (!socket.waitForConnected(timeLeft())) {
            explainRefusal(socket, name);
            return false;
        }
        // Windows: anybody can create a pipe with this name, and be there before the program that it belongs to.
        if (QString why; !Sys::ServiceManager::PipeServerTrusted(socket.socketDescriptor(), &why)) {
            warnNotTalking(name, why);
            socket.abort();
            return false;
        }
        socket.write(question + '\n');
        socket.flush();
        socket.waitForBytesWritten(timeLeft());
        const bool answered = readAnswer(socket);
        socket.abort();
        return answered;
    }

    void InstanceClient::explainRefusal([[maybe_unused]] const QLocalSocket &socket, [[maybe_unused]] const QString &name) {
#ifdef Q_OS_WIN
        if (socket.error() != QLocalSocket::SocketAccessError) return;
        if (Sys::ServiceManager::RunningAsLocalSystem() || Sys::ServiceManager::SelfElevated()) {
            return warnNotTalking(name, QStringLiteral("access denied. That headless FenOsa admits only the account it runs as"));
        }
        m_lockedOut = true;
        warnNotTalking(name, QStringLiteral("access denied. A headless FenOsa running as a service or as LocalSystem admits only "
                                            "Administrators and SYSTEM (run this from an elevated prompt); any other admits only the "
                                            "account it runs as"));
#endif
    }

    // Up to the end of the line, or until the other side leaves.
    bool InstanceClient::readAnswer(QLocalSocket &socket) {
        QByteArray received = socket.readAll();
        while (!received.contains('\n') && received.size() <= longestAnswer) {
            const int left = timeLeft();
            const bool more = left > 0 && socket.state() == QLocalSocket::ConnectedState && socket.waitForReadyRead(left);
            received += socket.readAll();
            if (!more) break;
        }
        const auto end = received.indexOf('\n');
        const bool hasLeft = socket.state() != QLocalSocket::ConnectedState;
        if (end < 0 && (!hasLeft || received.isEmpty())) return false;
        m_answer = end < 0 ? received : received.first(end);
        return true;
    }

    bool InstanceClient::isForbidden() const {
        return m_answer.trimmed() == kForbidden;
    }

    std::optional<qint64> InstanceClient::processOf(const QDir &dataFolder, const QString &asker, int timeoutMs) {
        InstanceClient client(dataFolder, timeoutMs);
        if (!client.ask("HELLO " + asker.toUtf8())) return std::nullopt;
        const auto words = client.answer().trimmed().split(' ');
        if (words.first() != "HEADLESS") return 0;
        for (const auto &word : words) {
            if (word.startsWith("pid=")) return qMax<qint64>(0, word.sliced(4).toLongLong());
        }
        return 0;
    }
} // namespace Headless
