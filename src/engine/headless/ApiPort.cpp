// FenOsa · 2026-12-23 · GPL-3.0
#include "include/engine/headless/ApiPort.h"

#include <QDeadlineTimer>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>

#include <algorithm>

namespace Headless {
    namespace {
        // For the connection, and again for the greeting.
        constexpr int greetingMs = 1000;

        bool meansEveryAddress(const QHostAddress &address) {
            return address == QHostAddress::Any || address == QHostAddress::AnyIPv4 || address == QHostAddress::AnyIPv6;
        }

        QHostAddress withoutScope(QHostAddress address) {
            address.setScopeId({});
            return address;
        }
    } // namespace

    ApiPort ApiPort::of(const RemoteApi::Config &config) {
        if (!config.address.isNull()) return {config.address, config.port};
        return {QHostAddress(config.lan ? QHostAddress::Any : QHostAddress::LocalHost), config.port};
    }

    QString ApiPort::text() const {
        auto host = address.toString();
        if (address == QHostAddress::Any) {
            host = QStringLiteral("*");
        } else if (address.protocol() == QAbstractSocket::IPv6Protocol) {
            host = QLatin1Char('[') + host + QLatin1Char(']');
        }
        return host + QLatin1Char(':') + QString::number(port);
    }

    ApiPort ApiPort::fromHere() const {
        if (address == QHostAddress::AnyIPv6) return {QHostAddress(QHostAddress::LocalHostIPv6), port};
        if (address.isNull() || meansEveryAddress(address)) return {QHostAddress(QHostAddress::LocalHost), port};
        return *this;
    }

    // Our API speaks first: it sends so many random bytes, and then waits for the other side.
    bool ApiPort::isHeldByFenOsa() const {
        const auto target = fromHere();
        QTcpSocket socket;
        socket.setProxy(QNetworkProxy::NoProxy);
        socket.connectToHost(target.address, target.port);
        if (!socket.waitForConnected(greetingMs)) return false;
        const QDeadlineTimer deadline(greetingMs);
        while (socket.bytesAvailable() < RemoteApi::kServerHelloSize && !deadline.hasExpired()) {
            if (!socket.waitForReadyRead(int(deadline.remainingTime()))) break;
        }
        const bool greeted = socket.bytesAvailable() == RemoteApi::kServerHelloSize;
        socket.abort();
        return greeted;
    }

    // By listening there for a moment. The API itself would log every try that fails.
    bool ApiPort::isFree() const {
        return QTcpServer().listen(address, port);
    }

    // 127.0.0.1 is always there, and its sisters 127.0.0.2 and so on are in no list of the system.
    bool ApiPort::canDisappear() const {
        return !address.isNull() && !meansEveryAddress(address) && !address.isLoopback();
    }

    bool ApiPort::isPresent() const {
        if (address.isNull() || meansEveryAddress(address)) return true;
        const auto wanted = withoutScope(address);
        const auto present = QNetworkInterface::allAddresses();
        return std::any_of(present.begin(), present.end(), [&](const QHostAddress &one) { return withoutScope(one).isEqual(wanted); });
    }
} // namespace Headless
