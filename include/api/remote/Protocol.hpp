// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QString>

// The wire protocol, version 1, as github.com/throneproj/Throne-api describes it in spec/protocol.md.
//
// The server starts with 16 random bytes, the client answers with the version and 16 of its own. Both make a key for each direction
// from these and the API key. Then come frames: four bytes of length, the text encrypted with ChaCha20-Poly1305, the tag.
namespace RemoteApi {
    constexpr quint16 kDefaultPort = 19095;

    constexpr char kProtocolVersion = 0x01;
    constexpr int kRandomSize = 16;
    constexpr int kServerHelloSize = kRandomSize;
    constexpr int kClientHelloSize = 1 + kRandomSize;

    constexpr int kKeySize = 32;
    constexpr int kTagSize = 16;
    constexpr int kFrameHeaderSize = 4;

    // What the length of a frame may be, text and tag together.
    constexpr quint32 kMaxClientFrame = 1u << 20;
    constexpr quint32 kMaxServerFrame = 64u << 20;

    // From the system's secure source.
    QByteArray RandomBytes(int size);

    // ---- The API key ----
    QByteArray GenerateKey();
    QString KeyToText(const QByteArray &key); // Base64 for web addresses, without padding
    QByteArray KeyFromText(const QString &text); // empty for anything that is not a key

    // ---- The frames ----
    struct SessionKeys {
        QByteArray c2s; // from the client to the server
        QByteArray s2c;
    };
    SessionKeys DeriveKeys(const QByteArray &key, const QByteArray &serverRandom, const QByteArray &clientRandom);

    // `counter` is the number of the frame in its direction. It is never sent, so a frame cannot be repeated or left out.
    QByteArray SealFrame(const QByteArray &key, quint64 counter, const QByteArray &plaintext);

    // `header` are the four bytes of length, `sealed` is the rest. False when the frame is not genuine; `plaintext` stays as it was.
    bool OpenFrame(const QByteArray &key, quint64 counter, const QByteArray &header, const QByteArray &sealed, QByteArray *plaintext);
}
