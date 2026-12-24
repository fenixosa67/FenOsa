// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/Message.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

namespace RemoteApi {
    namespace {
        bool isRequestMethod(const QString &method) {
            static const QStringList methods{QStringLiteral("GET"), QStringLiteral("POST"), QStringLiteral("PUT"), QStringLiteral("DELETE")};
            return methods.contains(method);
        }

        bool isRequestPath(const QString &path) {
            return path.startsWith(QLatin1Char('/')) && !path.contains(QLatin1Char('?')) && !path.contains(QLatin1Char('#'));
        }

        // Reads "query", an object of texts, and returns what is wrong with it.
        QString readRequestQuery(const QJsonObject &message, QHash<QString, QString> &query) {
            const auto found = message.constFind(QLatin1String("query"));
            if (found == message.constEnd()) return {};
            if (!found->isObject()) return QCoreApplication::translate("RemoteApi", "The query must be an object");
            const auto fields = found->toObject();
            for (auto field = fields.constBegin(); field != fields.constEnd(); ++field) {
                if (!field->isString()) return QCoreApplication::translate("RemoteApi", "Query value %1 is not a string").arg(field.key());
                query.insert(field.key(), field->toString());
            }
            return {};
        }

        // Returns what is wrong with the request.
        QString readRequest(const QByteArray &json, Request &request) {
            QJsonParseError syntax{};
            const auto document = QJsonDocument::fromJson(json, &syntax);
            if (syntax.error != QJsonParseError::NoError) {
                return QCoreApplication::translate("RemoteApi", "The request is not valid JSON: %1").arg(syntax.errorString());
            }
            if (!document.isObject()) return QCoreApplication::translate("RemoteApi", "The request is not a JSON object");
            const auto message = document.object();

            // Anything but a text reads as an empty one, which is neither a method nor a path.
            request.method = message.value(QLatin1String("method")).toString();
            if (!isRequestMethod(request.method)) {
                return QCoreApplication::translate("RemoteApi", "The method must be GET, POST, PUT or DELETE");
            }
            request.path = message.value(QLatin1String("path")).toString();
            if (!isRequestPath(request.path)) {
                return QCoreApplication::translate("RemoteApi", "The path must start with / and carry no query string or fragment");
            }
            const auto body = message.constFind(QLatin1String("body"));
            if (body != message.constEnd()) request.body = *body;
            return readRequestQuery(message, request.query);
        }

        // QJsonDocument writes objects and arrays only, but an answer may be any value.
        QByteArray jsonOfAny(const QJsonValue &value) {
            const QJsonArray wrapped{value.isUndefined() ? QJsonValue() : value};
            return QJsonDocument(wrapped).toJson(QJsonDocument::Compact).chopped(1).sliced(1);
        }
    }

    Response Response::Ok(const QJsonValue &body, int status) {
        return {.status = status, .body = body, .errorCode = {}, .errorMessage = {}};
    }

    Response Response::Error(int status, const QString &code, const QString &message) {
        return {.status = status, .body = {}, .errorCode = code, .errorMessage = message};
    }

    bool ParseRequest(const QByteArray &json, Request *request, QString *error) {
        Request read;
        const auto problem = readRequest(json, read);
        if (!problem.isEmpty()) {
            if (error != nullptr) *error = problem;
            return false;
        }
        read.peer = request->peer;
        read.admin = request->admin;
        *request = read;
        return true;
    }

    // Not made as one JSON object, because Qt sorts the keys and clients may count on the status being the first.
    QByteArray SerializeResponse(const Response &response) {
        const bool failed = response.status >= 400;
        const auto content = failed ? jsonOfAny(QJsonObject{{"code", response.errorCode}, {"message", response.errorMessage}})
                                    : jsonOfAny(response.body);
        const auto name = failed ? QByteArrayLiteral(",\"error\":") : QByteArrayLiteral(",\"body\":");
        return QByteArrayLiteral("{\"status\":") + QByteArray::number(response.status) + name + content + '}';
    }
}
