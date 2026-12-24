// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/RouterPending.hpp"
#include "include/engine/EngineTypes.h"

#include <QByteArray>
#include <QList>
#include <QTimer>

#include <array>
#include <optional>

namespace Engine {
    class EngineControl;
}

namespace RemoteApi {
    // GET /v1/events and GET /v1/logs: a client asks for what came after a cursor, and its request is held until there is something.
    class Feeds {
    public:
        Feeds(Engine::EngineControl &engine, QObject *owner);

        // To be called for every change that clients can see. It is no harm when nothing has really changed.
        void changed(Engine::ChangeTopics topics);

        std::optional<Response> events(const Request &request, const Responder &respond);
        std::optional<Response> logs(const Request &request, const Responder &respond);

    private:
        // Where the client has got to, and how long it wants to wait for more.
        struct Cursor {
            bool known = false; // from this run of the program; otherwise the client starts anew
            quint64 after = 0;
            int holdMs = 0;
        };
        // Returns what is wrong with the request.
        static QString readCursor(const Request &request, Cursor &cursor);

        struct Held {
            PendingPtr pending;
            quint64 after = 0;
            int limit = 0; // of lines; not used for events
        };
        static void dropAnswered(QList<Held> &requests);

        // How the parts looked that have no signal for every change. A write straight to the database is noticed by its revision.
        struct Snapshot {
            quint64 groupsRevision = 0;
            quint64 profilesRevision = 0;
            quint64 routesRevision = 0;
            quint64 settingsRevision = 0;
            QByteArray groups;
            QByteArray settings;
        };

        // ---- Events ----
        [[nodiscard]] bool isAnyNewer(quint64 cursor) const;
        [[nodiscard]] Response eventsSince(quint64 cursor, bool all) const;
        void answerEvents();
        void lookForChanges();
        [[nodiscard]] Engine::ChangeTopics changesInDatabase();

        // ---- Logs ----
        [[nodiscard]] static Response logsSince(bool known, quint64 cursor, int limit);
        void answerLogs();

        // True when FenOsa is on its way out. Everything that is held is answered then.
        bool endWhenExiting();

        Engine::EngineControl &engine;
        QObject *owner;

        quint64 lastChange = 0;
        std::array<quint64, 5> lastChangeOf{}; // by topic, in the order of the API

        QList<Held> heldEvents;
        QTimer settling;  // changes often come in bunches; one answer tells them all
        QTimer looking;   // while a request for events is held
        std::optional<QByteArray> lastStatus;
        std::optional<Snapshot> lastSeen;

        QList<Held> heldLogs;
        QTimer reading; // while a request for the log is held
    };
}
