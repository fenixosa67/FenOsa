// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/api/remote/Message.hpp"
#include "include/api/remote/Protocol.hpp"

#include <QAbstractSocket>
#include <QByteArray>
#include <QHostAddress>
#include <QList>
#include <QMutex>
#include <QObject>
#include <QPair>
#include <QString>

#include <functional>

class QThread;

namespace RemoteApi {
    class Listener;

    struct Config {
        bool enabled = false;
        bool lan = false;
        quint16 port = kDefaultPort;
        QByteArray key;
        // Who may connect from the local network, as address and prefix length; empty for everybody.
        QList<QPair<QHostAddress, int>> allow;
        // Clients in the local network may manage FenOsa. Those on this device always may.
        bool adminLan = false;
        // Null for what the settings mean: 127.0.0.1, or with `lan` every address.
        QHostAddress address;
    };

    struct ApplyResult {
        enum class State { Off, Listening, KeyInvalid, BindFailed };
        State state = State::Off;
        QHostAddress address;
        quint16 port = 0;
        QAbstractSocket::SocketError error = QAbstractSocket::UnknownSocketError;
        QString text; // for the user
    };

    // What the remote_api_* settings say. Main thread.
    Config ConfigFromSettings();

    // The API's server. The sockets live on a thread of their own; what is public here is for the main thread unless noted.
    class Server : public QObject {
        Q_OBJECT

    public:
        using Dispatcher = std::function<void(const Request &, const Responder &)>;

        static Server *instance();

        // Gets every request, on the main thread. To be set before the server is started.
        void setDispatcher(Dispatcher dispatcher);

        // Starts, moves or stops listening. Another key, address or port ends all connections.
        void apply(const Config &config);
        // The same, but waits for the outcome.
        ApplyResult applyAndWait(const Config &config);

        // Ends everything for good; answers that are on their way still get out.
        void shutdown();

        // How the last change went. Any thread.
        ApplyResult lastResult() const;
        // "Off", "Listening on 127.0.0.1:19095", or why it does not listen. Any thread.
        QString statusText() const;

    signals:
        void statusChanged(const QString &text);

    private:
        Server();
        ~Server() override;

        // False when there is nothing to do: after the end, or when it is off and was never on.
        bool wakeListener(const Config &config);
        void publish(const ApplyResult &result); // any thread
        void dispatch(const Request &request, const Responder &respond);

        QThread *thread = nullptr;
        Listener *listener = nullptr; // lives on `thread`
        Dispatcher dispatcher;
        bool ended = false;

        mutable QMutex mutex;
        ApplyResult published; // under the lock
    };
}
