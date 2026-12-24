// FenOsa · 2026-12-23 · GPL-3.0
#include "include/api/remote/Protocol.hpp"

#include "3rdparty/monocypher/monocypher.h"
#include "include/base/Compatibility.h"

#include <QCryptographicHash>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>
#include <QtEndian>

#include <array>

namespace RemoteApi {
    namespace {
        constexpr auto keyTextForm = QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals;

        const uint8_t *cryptoBytes(const QByteArray &data) { return reinterpret_cast<const uint8_t *>(data.constData()); }
        uint8_t *cryptoBytes(QByteArray &data) { return reinterpret_cast<uint8_t *>(data.data()); }

        // The cipher for one frame. Never more than one: for the next message Monocypher would change the key by itself, which is not
        // what RFC 8439 and so the other end do.
        class FrameCipher {
        public:
            FrameCipher(const QByteArray &key, quint64 counter) {
                std::array<uint8_t, 12> nonce{}; // four zeros, then the counter
                qToBigEndian(counter, nonce.data() + 4);
                crypto_aead_init_ietf(&context, cryptoBytes(key), nonce.data());
            }
            ~FrameCipher() { crypto_wipe(&context, sizeof context); }
            Q_DISABLE_COPY_MOVE(FrameCipher)

            crypto_aead_ctx context;
        };

        QByteArray directionKey(const char *label, const QByteArray &randoms, const QByteArray &key) {
            return QMessageAuthenticationCode::hash(label + randoms, key, QCryptographicHash::Sha256);
        }
    }

    QByteArray RandomBytes(int size) {
        if (size <= 0) return {};
        QByteArray bytes(size, Qt::Uninitialized);
        QRandomGenerator::system()->generate(bytes.begin(), bytes.end());
        return bytes;
    }

    // ---- The API key ----

    QByteArray GenerateKey() { return RandomBytes(kKeySize); }

    QString KeyToText(const QByteArray &key) { return QString::fromLatin1(key.toBase64(keyTextForm)); }

    QByteArray KeyFromText(const QString &text) {
        const auto written = text.trimmed();
        if (written.contains(QLatin1Char('='))) return {}; // Qt would take the padding, but a key never has any
        const auto key = QByteArray::fromBase64Encoding(written.toLatin1(), keyTextForm | QByteArray::AbortOnBase64DecodingErrors);
        return key && key.decoded.size() == kKeySize ? key.decoded : QByteArray();
    }

    // ---- The frames ----

    SessionKeys DeriveKeys(const QByteArray &key, const QByteArray &serverRandom, const QByteArray &clientRandom) {
        const auto randoms = serverRandom + clientRandom;
        return {.c2s = directionKey(Fenosa::Compat::kApiClientLabel, randoms, key),
                .s2c = directionKey(Fenosa::Compat::kApiServerLabel, randoms, key)};
    }

    QByteArray SealFrame(const QByteArray &key, quint64 counter, const QByteArray &plaintext) {
        if (key.size() != kKeySize) return {};
        const auto size = plaintext.size();
        QByteArray frame(kFrameHeaderSize + size + kTagSize, Qt::Uninitialized);
        auto *header = cryptoBytes(frame);
        auto *sealed = header + kFrameHeaderSize;
        qToBigEndian(static_cast<quint32>(size + kTagSize), header);

        FrameCipher cipher(key, counter);
        crypto_aead_write(&cipher.context, sealed, sealed + size, header, kFrameHeaderSize, cryptoBytes(plaintext), static_cast<size_t>(size));
        return frame;
    }

    bool OpenFrame(const QByteArray &key, quint64 counter, const QByteArray &header, const QByteArray &sealed, QByteArray *plaintext) {
        if (key.size() != kKeySize || header.size() != kFrameHeaderSize || sealed.size() < kTagSize) return false;
        if (qFromBigEndian<quint32>(header.constData()) != static_cast<quint32>(sealed.size())) return false;
        const auto size = sealed.size() - kTagSize;
        const auto *text = cryptoBytes(sealed);
        QByteArray opened(size, Qt::Uninitialized);

        FrameCipher cipher(key, counter);
        const bool genuine = crypto_aead_read(&cipher.context, cryptoBytes(opened), text + size, cryptoBytes(header), kFrameHeaderSize, text,
                                              static_cast<size_t>(size)) == 0;
        if (genuine) *plaintext = opened;
        return genuine;
    }
}
