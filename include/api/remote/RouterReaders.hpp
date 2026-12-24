// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Message.hpp"

#include <QJsonObject>
#include <QList>
#include <QRegularExpression>
#include <QString>

#include <optional>

// Reading what a request says, with one place for what is wrong with it.
namespace RemoteApi {
    // Whether the client wants to wait for the outcome, and for how long.
    struct Patience {
        bool wait = true;
        int timeoutMs = 0;

        // For work of which the client gets a first word in any case, once it has begun.
        [[nodiscard]] int limitMs() const { return wait ? timeoutMs : 0; }
    };

    // Profiles whose name has a match for a pattern; an empty pattern matches everything.
    class NameFilter {
    public:
        // Returns what is wrong with the pattern.
        QString set(const QString &pattern);
        [[nodiscard]] bool matches(const QString &name) const { return pattern.match(name).hasMatch(); }
        [[nodiscard]] bool isEmpty() const { return pattern.pattern().isEmpty(); }

    private:
        QRegularExpression pattern;
    };

    // Reads the fields of a JSON body. A field that is missing or null reads as nothing. The first one with a wrong type ends the
    // reading: from then on every call gives nothing, and error() is the answer for the client.
    class BodyReader {
    public:
        enum class Body { Required, Optional };
        BodyReader(const Request &request, Body kind);

        // ---- The fields ----
        [[nodiscard]] bool has(const QString &key) const;
        std::optional<bool> boolean(const QString &key);
        std::optional<double> number(const QString &key);
        std::optional<qint64> integer(const QString &key); // also 3.0, but nothing that a JSON number cannot hold exactly
        std::optional<int> id(const QString &key);
        std::optional<QString> text(const QString &key);
        NameFilter nameFilter(const QString &key);
        // "wait" and "timeout".
        Patience patience(bool waitByDefault, int defaultSeconds);
        // As it is, for fields with a type of their own; undefined after an error.
        [[nodiscard]] QJsonValue raw(const QString &key) const;
        [[nodiscard]] const QJsonObject &object() const { return body; }

        // ---- What is wrong ----
        [[nodiscard]] bool failed() const { return problem.has_value(); }
        [[nodiscard]] Response error() const { return problem.value_or(Response()); }
        void fail(const Response &answer); // only the first one counts

    private:
        // The field if it is there and nothing has gone wrong so far.
        [[nodiscard]] std::optional<QJsonValue> field(const QString &key) const;

        QJsonObject body;
        std::optional<Response> problem;
    };

    // "profiles", or "group" with an optional "name": the ids in order, each once. Unknown ones are an error.
    QList<int> readSelection(BodyReader &body);

    // An integer in the query, `fallback` when there is none. Nothing when it is no integer or out of range.
    std::optional<qint64> queryInteger(const Request &request, const QString &key, qint64 fallback, qint64 least, qint64 most);
}
