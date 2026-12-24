// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/net/Http.h"

#include <QByteArray>
#include <QNetworkAccessManager>
#include <QString>
#include <QUrl>

#include <functional>

class QIODevice;
class QNetworkReply;

namespace Engine::WebDav {
    // Thrown when an operation cannot go on. The text is for the user and never has the password in it.
    struct Failure {
        QString text;
    };

    struct Answer {
        int status = 0;
        QByteArray body;
        QByteArray etag;
        QByteArray location;

        [[nodiscard]] bool succeeded() const { return status >= 200 && status < 300; }
        [[nodiscard]] Failure failure() const;
    };

    // Takes the content of an answer with status 200 piece by piece, as it arrives. Returns an error text to stop there.
    using Receiver = std::function<QString(const QByteArray &piece)>;

    struct Request {
        QByteArray method = {};
        QUrl url;
        Http::Headers headers = {};
        QByteArray body = {};
        QIODevice *file = nullptr; // sent instead of the body
        Receiver receiver = {};    // the answer has no body then
        qint64 maxAnswer = 4 * 1024 * 1024;
        int silenceMs = 30000; // how long the server may say nothing
    };

    // Requests to one server. Belongs to the thread that made it.
    class Client {
    public:
        // Throws when the requests are to go through the profile and cannot.
        Client(const QString &user, const QString &password, bool useProxy);

        // One request; a redirect is an answer like any other. Throws when no whole answer arrives.
        Answer send(const Request &request) { return exchange(request, true); }

        // A GET that follows redirects, but not from https to http. The password is only for the server it was meant for.
        Answer fetch(Request request);

    private:
        QNetworkAccessManager manager;
        QByteArray credentials;
        bool checkCertificates;

        Answer exchange(const Request &request, bool withCredentials);
        QNetworkReply *start(const Request &request, bool withCredentials);
    };
}
