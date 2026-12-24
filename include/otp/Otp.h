// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

// One-time codes: RFC 4226 (by a counter) and RFC 6238 (by the clock), and the formats other apps keep their secrets in.
namespace OTP {
    // Both are stored as numbers in the database.
    enum class Algorithm { SHA1, SHA256, SHA512 };
    enum class Type { TOTP, HOTP };

    constexpr int DEFAULT_DIGITS = 6, MIN_DIGITS = 4, MAX_DIGITS = 10;
    constexpr int DEFAULT_PERIOD = 30, MIN_PERIOD = 1, MAX_PERIOD = 3600; // seconds

    struct Entry {
        QString name;
        QString issuer;
        QString secret; // Base32
        Algorithm algorithm = Algorithm::SHA1;
        Type type = Type::TOTP;
        int digits = DEFAULT_DIGITS;
        int period = DEFAULT_PERIOD; // TOTP
        qint64 counter = 0;          // HOTP
    };

    // For an unknown name `ok` is false and the answer is the default.
    QString AlgorithmToString(Algorithm algorithm);
    Algorithm AlgorithmFromString(const QString &name, bool *ok = nullptr);
    QString TypeToString(Type type);
    Type TypeFromString(const QString &name, bool *ok = nullptr);

    // In any case, with or without separators and padding.
    QByteArray Base32Decode(const QString &text, bool *ok = nullptr);
    QString Base32Encode(const QByteArray &bytes);
    QString NormalizeSecret(const QString &secret); // empty when it is not one

    // What is wrong with it, for the user; empty when it can give codes.
    QString Validate(const Entry &entry);
    // `time`: seconds since 1970, now by default.
    QString GenerateCode(const Entry &entry, qint64 time = -1);
    int SecondsRemaining(const Entry &entry, qint64 time = -1); // 0 for HOTP

    QString ExportToLink(const Entry &entry);
    // Google Authenticator's "transfer accounts". It knows only 6 or 8 digits and steps of 30 seconds.
    QString ExportToMigrationLink(const QList<Entry> &entries);
    QByteArray ExportToJson(const QList<Entry> &entries);

    // Reads what the functions above write, links of other apps, one per line, and bare secrets.
    // Whatever would give wrong codes is left out, with the reason in `problems`; a secret is never repeated there.
    QList<Entry> ParseAny(const QString &text, QStringList *problems = nullptr);
}
