// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonValue>
#include <QString>

#include <functional>

// What travels inside the encrypted frames: JSON requests and JSON answers.
namespace RemoteApi {
    struct Request {
        QString method;
        QString path;
        QHash<QString, QString> query;
        QJsonValue body; // null when there is none

        // Not from the client: the server fills these in.
        QString peer;       // the client's address, for the log
        bool admin = false; // may manage FenOsa: a client on this device, or any when the user has allowed that
    };

    struct Response {
        int status = 200;
        QJsonValue body;

        // From status 400 on these are sent instead of the body.
        QString errorCode;
        QString errorMessage;

        static Response Ok(const QJsonValue &body, int status = 200);
        static Response Error(int status, const QString &code, const QString &message);
    };

    // Any thread. Only the first call counts.
    using Responder = std::function<void(const Response &)>;

    // False with a text for the client; the request is left alone then.
    bool ParseRequest(const QByteArray &json, Request *request, QString *error);

    QByteArray SerializeResponse(const Response &response);
}
