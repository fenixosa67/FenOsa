// FenOsa · 2026-12-22 · GPL-3.0
#pragma once

#include <QLocalServer>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

class QLocalSocket;

namespace Fenosa {
    // The way to the copy of the program that owns a data folder. A later copy connects, writes lines and leaves; the owner may
    // answer through the socket it gets with each line.
    class InstanceChannel : public QObject {
        Q_OBJECT

    public:
        // A visitor that writes more than this is cut off.
        static constexpr qsizetype kLimit = 4 * 1024 * 1024;

        InstanceChannel(const QString &name, QLocalServer::SocketOptions access, QObject *parent = nullptr);

        bool open();
        // Stops listening and removes the socket file (Unix).
        void close();

        [[nodiscard]] const QString &name() const { return m_name; }
        [[nodiscard]] QString error() const { return m_server.errorString(); }

        // Decides by the descriptor of the connected socket whether the listener may read our lines.
        using Trust = std::function<bool(qintptr descriptor)>;

        // Writes the lines to the owner. False: nobody listens under this name, or trust refused the one who does.
        static bool send(const QString &name, const QStringList &lines, const Trust &trust = {});

    signals:
        void visited(QLocalSocket *visitor);
        // Trimmed, never empty. The visitor may have left already, but the socket exists during the call.
        void lineReceived(QLocalSocket *visitor, const QString &line);

    private:
        void welcome(QLocalSocket *visitor);

        QString m_name;
        QLocalServer m_server;
    };
} // namespace Fenosa
