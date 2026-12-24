// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/InstanceServer.h"

#include "FenOsaVersion.h"
#include "include/base/Log.h"
#include "include/engine/headless/InstanceName.h"
#include "include/startup/InstanceChannel.h"
#include "include/sys/ServiceManager.hpp"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QTimer>
#include <QUrl>

#include <chrono>
#include <utility>

namespace Headless {
    namespace {
        // Nobody may keep a connection open for nothing.
        constexpr std::chrono::seconds longestVisit{5};
        constexpr char answeredProperty[] = "fenosaHeadlessAnswered";
        constexpr qsizetype longestLoggedName = 64;

        // What another program calls itself goes into our log: short, and on one line.
        QString forLog(const QString &name) {
            auto text = name.left(longestLoggedName);
            for (auto &letter : text) {
                if (letter < QChar(0x20) || letter == QChar(0x7f)) letter = QLatin1Char('?');
            }
            return text;
        }

        bool isLink(const QString &line) {
            return line.startsWith(QLatin1String("fenosa://"), Qt::CaseInsensitive) || line.startsWith(QLatin1String("file://"), Qt::CaseInsensitive);
        }

        // Not the whole link: there may be the secret address of a subscription in it.
        QString linkForLog(const QString &link) {
            const QUrl url(link);
            const auto scheme = url.scheme().toLower();
            const bool hasAction = scheme == QLatin1String("fenosa") && !url.host().isEmpty();
            return scheme + QStringLiteral("://") + (hasAction ? forLog(url.host()) : QString());
        }

        QByteArray greet(const QString &client) {
            LOG_DEBUG(QStringLiteral("[Instance] HELLO from %1").arg(forLog(client)));
            return QStringLiteral("HEADLESS pid=%1 version=%2").arg(QString::number(QCoreApplication::applicationPid()), QStringLiteral(FENOSA_VERSION)).toUtf8();
        }

        QByteArray refuseLink(const QString &link) {
            LOG_WARN(QStringLiteral("[Instance] Refused a %1 link from another launch: headless FenOsa takes links and files through fenosactl.")
                         .arg(linkForLog(link)));
            return "REJECT headless";
        }

        QByteArray answerTo(const QString &line, const std::function<QJsonObject()> &health) {
            if (line == QLatin1String("HEALTH")) return QJsonDocument(health()).toJson(QJsonDocument::Compact);
            if (line == QLatin1String("HELLO")) return greet({});
            if (line.startsWith(QLatin1String("HELLO "))) return greet(line.sliced(6).trimmed());
            return isLink(line) ? refuseLink(line) : QByteArrayLiteral("ERR unknown");
        }

        // The pipe of a service lets only administrators in anyway. This makes sure.
        bool isForAdministrators() {
#ifdef Q_OS_WIN
            return Sys::ServiceManager::IsService() || Sys::ServiceManager::RunningAsLocalSystem();
#else
            return false;
#endif
        }

        // With UserAccessOption the pipe of a service would keep administrators out, and WorldAccessOption lets everybody answer
        // under its name. Without either Windows lets in the system and administrators.
        QLocalServer::SocketOptions accessToChannel() {
            return isForAdministrators() ? QLocalServer::NoOptions : QLocalServer::UserAccessOption;
        }

        bool mayAsk(const QLocalSocket *visitor) {
            if (Sys::ServiceManager::LocalClientIsAdmin(visitor->socketDescriptor())) return true;
            LOG_DEBUG(QStringLiteral("[Instance] Refused a client that is neither SYSTEM nor an administrator."));
            return false;
        }

        // Only the first line counts.
        bool isFirstLine(QLocalSocket *visitor) {
            if (visitor->state() != QLocalSocket::ConnectedState || visitor->property(answeredProperty).toBool()) return false;
            visitor->setProperty(answeredProperty, true);
            return true;
        }

        void sayAndLeave(QLocalSocket *visitor, const QByteArray &answer) {
            visitor->write(answer + '\n');
            visitor->flush();
            // Not at once: the channel is still reading from the visitor.
            QMetaObject::invokeMethod(visitor, [visitor] { visitor->disconnectFromServer(); }, Qt::QueuedConnection);
        }
    } // namespace

    std::unique_ptr<Fenosa::InstanceChannel> openChannel(const QDir &dataFolder, QString &problem) {
        const InstanceName names(dataFolder, InstanceName::Purpose::Listen);
        const auto usual = names.usual();
        if (usual.isEmpty()) return nullptr;
        auto channel = std::make_unique<Fenosa::InstanceChannel>(usual, accessToChannel());
        if (channel->open()) return channel;
        const auto failure = QStringLiteral("%1: %2").arg(usual, channel->error());
#ifdef Q_OS_WIN
        Q_UNUSED(problem)
        LOG_WARN(QStringLiteral("could not listen on the instance pipe %1; running without it, so --health, --print-connection and "
                                "--check cannot reach this process").arg(failure));
        return channel;
#else
        // FAT, sshfs and others take no sockets. Qt cannot tell this from other errors.
        const auto spare = names.spare();
        if (spare.isEmpty() || spare == usual) {
            problem = QStringLiteral("could not listen on the instance socket %1").arg(failure);
            return nullptr;
        }
        channel = std::make_unique<Fenosa::InstanceChannel>(spare, accessToChannel());
        if (!channel->open()) {
            problem = QStringLiteral("could not listen on the instance socket %1, nor on %2: %3").arg(failure, spare, channel->error());
            return nullptr;
        }
        LOG_WARN(QStringLiteral("could not listen on the instance socket %1; listening on %2 instead").arg(failure, spare));
        return channel;
#endif
    }

    void answerVisitors(Fenosa::InstanceChannel &channel, std::function<QJsonObject()> health) {
        using Fenosa::InstanceChannel;
        QObject::connect(&channel, &InstanceChannel::visited, &channel, [](QLocalSocket *visitor) {
            QTimer::singleShot(longestVisit, visitor, [visitor] { visitor->abort(); });
        });
        QObject::connect(&channel, &InstanceChannel::lineReceived, &channel,
                         [health = std::move(health), guarded = isForAdministrators()](QLocalSocket *visitor, const QString &line) {
                             if (!isFirstLine(visitor)) return;
                             sayAndLeave(visitor, !guarded || mayAsk(visitor) ? answerTo(line, health) : QByteArray(kForbidden));
                         });
    }
} // namespace Headless
