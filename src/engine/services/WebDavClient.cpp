// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/services/WebDavClient.h"

#include "FenOsaVersion.h"
#include "include/database/DatabaseManager.h"
#include "include/database/SettingsRepo.h"

#include <QEventLoop>
#include <QIODevice>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QSslConfiguration>
#include <QSslSocket>

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <tuple>

namespace Engine::WebDav {
    namespace {
        constexpr int webDavMaxRedirects = 5;

        int webDavStatus(const QNetworkReply &reply) {
            return reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        }

        bool isHttps(const QUrl &url) { return url.scheme() == QLatin1String("https"); }

        auto originOf(const QUrl &url) { return std::tuple(url.scheme(), url.host(), url.port(isHttps(url) ? 443 : 80)); }

        // Where an answer sends the client that asked at `asked`; nothing when it does not, or to a place where it must not go.
        std::optional<QUrl> redirectOf(const Answer &answer, const QUrl &asked) {
            constexpr int moved[] = {301, 302, 303, 307, 308};
            const auto location = answer.location.trimmed();
            if (location.isEmpty() || std::ranges::find(moved, answer.status) == std::end(moved)) return std::nullopt;
            const auto next = asked.resolved(QUrl::fromEncoded(location, QUrl::TolerantMode));
            const bool allowed = isHttps(next) || (next.scheme() == QLatin1String("http") && !isHttps(asked));
            return allowed && next.isValid() && !next.host().isEmpty() ? std::optional(next) : std::nullopt;
        }

        // Why there is no usable answer; empty when there is one.
        QString brokenAnswer(const QNetworkReply &reply) {
            const auto status = webDavStatus(reply);
            const auto error = reply.error();
            // An error status is an answer. A good one with an error was cut off on the way.
            const bool whole = status != 0 && (error == QNetworkReply::NoError || status < 200 || status >= 300);
            if (whole) return {};
            if (error == QNetworkReply::OperationCanceledError) return QObject::tr("The server did not answer in time.");
            const auto reason = reply.errorString();
            return reason.isEmpty() ? QObject::tr("The server could not be reached.") : reason;
        }
    }

    Failure Answer::failure() const {
        if (status >= 300 && status < 400) {
            const auto target = QString::fromUtf8(location).simplified().left(200);
            if (target.isEmpty()) return {QObject::tr("The server answered with a redirect (HTTP %1); check the server URL.").arg(status)};
            return {QObject::tr("The server redirected to %1; check the server URL.").arg(target)};
        }
        switch (status) {
            case 401: return {QObject::tr("Wrong username or password.")};
            case 403: return {QObject::tr("Permission denied.")};
            case 404: return {QObject::tr("Not found.")};
            default: break;
        }
        if (status >= 500 && status < 600) return {QObject::tr("Server error (HTTP %1).").arg(status)};
        return {QObject::tr("HTTP %1").arg(status)};
    }

    Client::Client(const QString &user, const QString &password, bool useProxy)
        : checkCertificates(!Configs::dataManager->settingsRepo->net_insecure) {
        const auto route = Http::RouteFor(useProxy);
        if (!route.error.isEmpty()) throw Failure{route.error};
        if (route.proxy) manager.setProxy(*route.proxy);
        if (!user.isEmpty() || !password.isEmpty()) credentials = "Basic " + (user + u':' + password).toUtf8().toBase64();
    }

    QNetworkReply *Client::start(const Request &request, bool withCredentials) {
        QNetworkRequest message(request.url);
        message.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        message.setTransferTimeout(request.silenceMs);
        message.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("FenOsa/" FENOSA_VERSION));
        if (withCredentials && !credentials.isEmpty()) message.setRawHeader("Authorization", credentials);
        for (const auto &[name, value] : request.headers) message.setRawHeader(name, value);
        if (!checkCertificates) {
            auto tls = message.sslConfiguration();
            tls.setPeerVerifyMode(QSslSocket::VerifyNone);
            message.setSslConfiguration(tls);
        }
        if (request.file != nullptr) {
            message.setHeader(QNetworkRequest::ContentLengthHeader, request.file->size());
            return manager.sendCustomRequest(message, request.method, request.file);
        }
        if (request.method == "GET") return manager.get(message);
        // Without a body there is to be no Content-Length either.
        return request.body.isEmpty() ? manager.sendCustomRequest(message, request.method)
                                      : manager.sendCustomRequest(message, request.method, request.body);
    }

    Answer Client::exchange(const Request &request, bool withCredentials) {
        const std::unique_ptr<QNetworkReply, QScopedPointerDeleteLater> reply(start(request, withCredentials));
        Answer answer;
        QString problem;
        qint64 arrived = 0;
        const auto take = [&] {
            if (!problem.isEmpty()) return;
            const auto piece = reply->readAll();
            if (piece.isEmpty()) return;
            arrived += piece.size();
            if (arrived > request.maxAnswer) problem = QObject::tr("The server sent more than %1 MB.").arg(request.maxAnswer / (1024 * 1024));
            else if (!request.receiver) answer.body += piece;
            else if (webDavStatus(*reply) == 200) problem = request.receiver(piece);
            if (!problem.isEmpty()) reply->abort();
        };
        QEventLoop loop;
        QObject::connect(reply.get(), &QNetworkReply::readyRead, &loop, take);
        QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
        if (!reply->isFinished()) loop.exec();
        take();

        if (problem.isEmpty()) problem = brokenAnswer(*reply);
        if (!problem.isEmpty()) throw Failure{problem};
        answer.status = webDavStatus(*reply);
        answer.etag = reply->rawHeader("ETag");
        answer.location = reply->rawHeader("Location");
        return answer;
    }

    Answer Client::fetch(Request request) {
        request.method = "GET";
        const auto origin = originOf(request.url);
        bool atHome = true;
        for (int redirects = 0;; ++redirects) {
            auto answer = exchange(request, atHome);
            const auto next = redirectOf(answer, request.url);
            if (!next || redirects == webDavMaxRedirects) return answer;
            // Once away the password stays out of it, even if the next server sends the client back.
            atHome = atHome && originOf(*next) == origin;
            request.url = *next;
        }
    }
}
