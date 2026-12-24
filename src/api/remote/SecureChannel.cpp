// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/SecureChannel.hpp"

#include <QIODevice>
#include <QtEndian>

#include <limits>

namespace RemoteApi {
    namespace {
        constexpr auto lastFrameNumber = std::numeric_limits<quint64>::max();
    }

    SecureChannel::SecureChannel(QIODevice *device, const QByteArray &apiKey)
        : device(device), apiKey(apiKey), serverRandom(RandomBytes(kRandomSize)) {}

    void SecureChannel::greet() { device->write(serverRandom); }

    SecureChannel::Event SecureChannel::readHello() {
        if (device->bytesAvailable() < kClientHelloSize) return Event::NeedsMore;
        const auto hello = device->read(kClientHelloSize);
        if (hello.front() != kProtocolVersion) return Event::BadVersion;
        keys = DeriveKeys(apiKey, serverRandom, hello.sliced(1));
        return Event::Greeted;
    }

    SecureChannel::Event SecureChannel::read(QByteArray &message) {
        if (keys.c2s.isEmpty()) return readHello();
        if (header.isEmpty()) {
            if (device->bytesAvailable() < kFrameHeaderSize) return Event::NeedsMore;
            header = device->read(kFrameHeaderSize);
            length = qFromBigEndian<quint32>(header.constData());
            if (length < static_cast<quint32>(kTagSize) || length > kMaxClientFrame) return Event::BadLength;
        }
        sealed += device->read(static_cast<qint64>(length) - sealed.size());
        if (sealed.size() < static_cast<qsizetype>(length)) return Event::NeedsMore;

        if (received == lastFrameNumber) return Event::UsedUp;
        const bool genuine = OpenFrame(keys.c2s, received, header, sealed, &message);
        header.clear();
        sealed.clear();
        if (!genuine) return Event::NotGenuine;
        ++received;
        return Event::Message;
    }

    bool SecureChannel::send(const QByteArray &message) {
        if (sent == lastFrameNumber) return false;
        device->write(SealFrame(keys.s2c, sent++, message));
        return true;
    }
}
