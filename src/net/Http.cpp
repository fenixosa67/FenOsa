// FenOsa · 2026-12-23 · GPL-3.0
#include "include/net/Http.h"

#include "include/base/Threads.h"
#include "include/base/UserLog.h"

#include <QDir>
#include <QEventLoop>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QSslConfiguration>
#include <QSslError>
#include <QTimer>
#include <QStringList>

#include <memory>
#include <mutex>

using namespace Qt::StringLiterals;

namespace Http {
    namespace {
        constexpr int answerWithinMs = 10000;     // without a byte
        constexpr int downloadStallsAfterMs = 30000;
        constexpr qint64 pieceBytes = 1024 * 1024;
        constexpr qint64 reserveAtMost = 256 * pieceBytes;

        std::mutex sinkLock;
        std::shared_ptr<const ProgressSink> progressSink;

        std::shared_ptr<const ProgressSink> currentSink() {
            const std::lock_guard hold(sinkLock);
            return progressSink;
        }

        void tell(const std::optional<Progress> &progress) {
            if (!currentSink()) return;
            // Looked up again there: the window may have taken its sink back by then.
            runOnUiThread([progress] {
                if (const auto sink = currentSink()) (*sink)(progress);
            });
        }

        bool isSuccess(int status) {
            return status >= 200 && status < 300;
        }

        // One GET on the calling thread.
        class Request {
            QNetworkAccessManager manager; // owns the reply too, so it has to go last
            bool checked;

        public:
            Request(const QString &url, const Route &route, int silenceMs, bool checkCertificate) : checked(checkCertificate) {
                manager.setTransferTimeout(silenceMs);
                if (route.proxy) manager.setProxy(*route.proxy);
                request.setUrl(QUrl(url));
                request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
                if (checked) return;
                auto tls = request.sslConfiguration();
                tls.setPeerVerifyMode(QSslSocket::VerifyNone);
                request.setSslConfiguration(tls);
            }

            // Runs until the answer is complete, gone or aborted; onData may read from the reply or abort it.
            template <class OnData>
            QNetworkReply &run(OnData onData, int deadlineMs = 0) {
                reply.reset(manager.get(request));
                QObject::connect(reply.get(), &QNetworkReply::sslErrors, reply.get(), [this](const QList<QSslError> &errors) {
                    QStringList reasons;
                    for (const auto &error : errors) reasons << error.errorString();
                    LogForUser(u"SSL Errors: %1 %2"_s.arg(reasons.join(u','), checked ? QString() : u"(Ignored)"_s));
                });
                QObject::connect(reply.get(), &QNetworkReply::readyRead, reply.get(), onData);
                QEventLoop loop;
                QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
                // Qt's transfer timeout restarts on every byte. A slow trickle must
                // not occupy the serial subscription queue indefinitely.
                QTimer deadline;
                deadline.setSingleShot(true);
                if (deadlineMs > 0) {
                    QObject::connect(&deadline, &QTimer::timeout, &loop, [this] {
                        expired = true;
                        reply->abort();
                    });
                    deadline.start(deadlineMs);
                }
                if (!reply->isFinished()) loop.exec();
                return *reply;
            }

            [[nodiscard]] int status() const {
                return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            }

            // The length the server names; -1: none. Qt drops it for a body that it unpacks itself.
            [[nodiscard]] qint64 announced() const {
                const auto length = reply->header(QNetworkRequest::ContentLengthHeader);
                return length.isValid() ? length.toLongLong() : -1;
            }

            bool expired = false;
            QNetworkRequest request;
            std::unique_ptr<QNetworkReply> reply;
        };
    }

    QString Response::header(QByteArrayView name) const {
        for (const auto &[key, value] : headers) {
            if (key.compare(name, Qt::CaseInsensitive) == 0) return QString::fromUtf8(value);
        }
        return {};
    }

    void SetProgressSink(ProgressSink sink) {
        auto next = sink ? std::make_shared<const ProgressSink>(std::move(sink)) : nullptr;
        const std::lock_guard hold(sinkLock);
        progressSink.swap(next);
    }

    Response Get(const QString &url, const Options &options) {
        Response response;
        if (!QSslSocket::isProtocolSupported(options.tls)) {
            response.error = QObject::tr("The selected TLS version is not supported on this system.");
            return response;
        }
        const auto route = RouteFor(options.useProxy, options.subscriptionDownload);
        if (!route.error.isEmpty()) {
            response.error = route.error;
            return response;
        }

        const auto policy = CurrentPolicy();
        Request get(url, route, answerWithinMs, policy.checkCertificates || options.strictTls);
        auto tls = get.request.sslConfiguration();
        tls.setProtocol(options.tls);
        get.request.setSslConfiguration(tls);
        if (options.sameOriginOnly) get.request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
        get.request.setAttribute(QNetworkRequest::Http2AllowedAttribute, options.http2);
        get.request.setHeader(QNetworkRequest::UserAgentHeader, options.userAgent.isEmpty() ? policy.userAgent : options.userAgent);
        for (const auto &[name, value] : options.headers) get.request.setRawHeader(name, value);

        bool tooLong = false;
        const auto take = [&] {
            if (tooLong) return;
            if (response.data.isEmpty()) {
                const auto length = get.announced();
                if (length > 0 && length <= (options.maxBytes > 0 ? options.maxBytes : reserveAtMost)) response.data.reserve(length);
            }
            response.data += get.reply->readAll();
            tooLong = options.maxBytes > 0 && response.data.size() > options.maxBytes;
            if (tooLong) get.reply->abort();
        };
        auto &reply = get.run(take, options.subscriptionDownload ? 20000 : options.deadlineMs);
        if (reply.isOpen()) take();

        response.headers = reply.rawHeaderPairs();
        response.status = get.status();
        if (get.expired) {
            response.data.clear();
            response.error = QObject::tr("Время загрузки подписки истекло. Повторите обновление.");
        } else if (tooLong) {
            response.data.clear();
            response.error = QObject::tr("Response larger than %1 MB").arg(options.maxBytes / (1024 * 1024));
        } else if (reply.error() != QNetworkReply::NoError) {
            response.error = reply.errorString();
        }
        return response;
    }

    QString Download(const QString &url, const QString &fileName, bool useProxy) {
        const auto route = RouteFor(useProxy);
        if (!route.error.isEmpty()) return route.error;

        const auto policy = CurrentPolicy();
        QSaveFile file(QDir(policy.folder).filePath(fileName));
        QString problem; // of the file, not of the network
        qint64 saved = 0;
        QByteArray piece;
        Request get(url, route, downloadStallsAfterMs, policy.checkCertificates);
        const auto save = [&](qint64 atLeast) {
            // The body of an error page is not the file.
            if (!problem.isEmpty() || (get.status() != 0 && !isSuccess(get.status()))) return;
            while (get.reply->bytesAvailable() >= atLeast) {
                if (!file.isOpen() && !file.open(QIODevice::WriteOnly)) problem = QObject::tr("Could not open file.");
                if (problem.isEmpty()) {
                    piece = get.reply->read(pieceBytes);
                    if (piece.isEmpty()) return;
                    if (file.write(piece) != piece.size()) problem = QObject::tr("Could not write file.");
                }
                if (!problem.isEmpty()) {
                    get.reply->abort();
                    return;
                }
                saved += piece.size();
            }
        };
        const auto &reply = get.run([&] {
            tell(Progress{fileName, saved + get.reply->bytesAvailable(), get.announced()});
            save(pieceBytes);
        });
        tell(std::nullopt);
        if (reply.error() == QNetworkReply::NoError) save(1);

        // From here on a return leaves the old file as it was.
        if (!problem.isEmpty()) return problem;
        if (reply.error() == QNetworkReply::OperationCanceledError) { // the program never cancels one, so it is the timeout
            return QObject::tr("Download stalled: no data arrived for %1 seconds.").arg(downloadStallsAfterMs / 1000);
        }
        if (reply.error() != QNetworkReply::NoError) return reply.errorString();
        if (const int status = get.status(); status != 0 && !isSuccess(status)) {
            return QObject::tr("Download failed: server returned HTTP status %1.").arg(status);
        }
        if (saved == 0) return QObject::tr("Download failed: the server returned an empty response.");
        if (get.announced() >= 0 && get.announced() != saved) return QObject::tr("Download failed: the file arrived incomplete.");
        return file.commit() ? QString() : QObject::tr("Could not save downloaded file.");
    }
}
