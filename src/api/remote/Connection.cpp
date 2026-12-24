// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/Connection.hpp"

#include "include/api/remote/Server.hpp"

#include <QDeadlineTimer>
#include <QTcpSocket>

namespace RemoteApi {
    namespace {
        constexpr int greetingTimeoutMs = 10 * 1000;
        constexpr int silenceTimeoutMs = 60 * 1000; // between two requests, and while one is arriving
        constexpr qint64 socketReadBuffer = 64 * 1024;
    }

    Connection::Connection(quint64 id, const Peer &peer, QTcpSocket *socket, const QByteArray &apiKey, Observer *observer, QObject *parent)
        : QObject(parent), id(id), peer(peer), socket(socket), observer(observer), channel(socket, apiKey) {
        socket->setParent(this);
        socket->setReadBufferSize(socketReadBuffer);
        socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        patience.setSingleShot(true);

        connect(socket, &QTcpSocket::readyRead, this, &Connection::readMore);
        connect(socket, &QTcpSocket::bytesWritten, this, &Connection::readMore);
        connect(socket, &QTcpSocket::disconnected, this, &Connection::close);
        connect(socket, &QTcpSocket::errorOccurred, this, &Connection::close);
        connect(&patience, &QTimer::timeout, this, &Connection::close);
    }

    void Connection::start() {
        channel.greet();
        patience.start(greetingTimeoutMs);
        readMore();
    }

    void Connection::readMore() {
        QByteArray message;
        while (phase == Phase::Greeting || (phase == Phase::Reading && socket->bytesToWrite() == 0)) {
            if (!handle(channel.read(message), message)) return;
        }
    }

    bool Connection::handle(SecureChannel::Event event, const QByteArray &message) {
        const auto refuse = [this](const QString &reason) {
            observer->misbehaved(*this, reason);
            close();
            return false;
        };
        switch (event) {
            case SecureChannel::Event::NeedsMore:
                return false;
            case SecureChannel::Event::Greeted:
                phase = Phase::Reading;
                patience.start(silenceTimeoutMs);
                return true;
            case SecureChannel::Event::Message:
                phase = Phase::Answering;
                patience.stop();
                ++requests;
                observer->keyProved(*this);
                observer->received(*this, message);
                return true;
            case SecureChannel::Event::BadVersion:
                return refuse(Server::tr("unsupported protocol version"));
            case SecureChannel::Event::BadLength:
                return refuse(Server::tr("invalid frame length"));
            case SecureChannel::Event::NotGenuine:
                return refuse(Server::tr("a frame failed authentication, most likely the key is wrong"));
            case SecureChannel::Event::UsedUp:
                break;
        }
        close();
        return false;
    }

    void Connection::send(const Response &response) {
        if (phase != Phase::Answering) return;
        auto message = SerializeResponse(response);
        if (message.size() > static_cast<qsizetype>(kMaxServerFrame) - kTagSize) {
            message = SerializeResponse(Response::Error(500, QStringLiteral("internal"), Server::tr("The response is too large")));
        }
        if (!channel.send(message)) {
            close();
            return;
        }
        phase = Phase::Reading;
        patience.start(silenceTimeoutMs);
    }

    void Connection::flush(int timeoutMs) {
        QDeadlineTimer deadline(timeoutMs);
        while (phase != Phase::Closed && socket->bytesToWrite() > 0 && !deadline.hasExpired()) {
            if (!socket->waitForBytesWritten(static_cast<int>(deadline.remainingTime()))) return;
        }
    }

    void Connection::close() {
        if (phase == Phase::Closed) return;
        phase = Phase::Closed;
        patience.stop();
        disconnect(socket, nullptr, this, nullptr);
        socket->abort();
        observer->closed(*this);
        deleteLater();
    }
}
