// FenOsa · 2026-12-23 · GPL-3.0
#include "include/otp/Otp.h"

#include "include/validation/ValidationText.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QObject>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>
#include <QtEndian>

#include <algorithm>
#include <limits>
#include <optional>

using namespace Qt::StringLiterals;

namespace OTP {
    namespace {
        constexpr char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

        // Why an entry is left out.
        struct Problem {
            QString text;
        };

        Problem problem(const Entry &entry, const char *text, const QString &value = {}) {
            const auto label = !entry.name.isEmpty() ? entry.name : !entry.issuer.isEmpty() ? entry.issuer : ValidationText::tr("Unnamed entry");
            const auto line = ValidationText::tr(text);
            return {line.contains(u"%2"_s) ? line.arg(label, value) : line.arg(label)};
        }

        // The values of an entry as text, whatever format they come from; a missing one keeps its default.
        struct Fields {
            QString type, secret;
            std::optional<QString> algorithm, digits, period, counter;
        };

        std::optional<qint64> number(const QString &text, qint64 least, qint64 most) {
            bool ok = false;
            const auto value = text.trimmed().toLongLong(&ok);
            return ok && value >= least && value <= most ? std::optional(value) : std::nullopt;
        }

        void read(Entry &entry, const Fields &fields) {
            bool known = false;
            entry.type = TypeFromString(fields.type, &known);
            if (!known) throw problem(entry, QT_TRANSLATE_NOOP("Validation", "%1: type \"%2\" is not supported (only totp and hotp)."), fields.type);
            if (fields.secret.trimmed().isEmpty()) throw problem(entry, QT_TRANSLATE_NOOP("Validation", "%1: there is no secret."));
            entry.secret = NormalizeSecret(fields.secret);
            if (entry.secret.isEmpty()) throw problem(entry, QT_TRANSLATE_NOOP("Validation", "%1: the secret is not valid base32 (letters A-Z and digits 2-7)."));
            if (fields.algorithm) {
                entry.algorithm = AlgorithmFromString(*fields.algorithm, &known);
                if (!known) {
                    throw problem(entry, QT_TRANSLATE_NOOP("Validation", "%1: algorithm \"%2\" is not supported (only SHA1, SHA256 and SHA512), so its codes would be wrong."),
                                  *fields.algorithm);
                }
            }
            const auto limits = [](const Problem &p, int least, int most) { return Problem{p.text.arg(QString::number(least), QString::number(most))}; };
            if (fields.digits) {
                const auto digits = number(*fields.digits, MIN_DIGITS, MAX_DIGITS);
                if (!digits) throw limits(problem(entry, QT_TRANSLATE_NOOP("Validation", "%1: %2 digits are not supported (use %3 to %4)."), *fields.digits), MIN_DIGITS, MAX_DIGITS);
                entry.digits = static_cast<int>(*digits);
            }
            // The other type's value has no meaning, so it cannot be wrong either.
            if (fields.period && entry.type == Type::TOTP) {
                const auto period = number(*fields.period, MIN_PERIOD, MAX_PERIOD);
                if (!period) {
                    throw limits(problem(entry, QT_TRANSLATE_NOOP("Validation", "%1: a period of \"%2\" seconds is not supported (use %3 to %4)."), *fields.period), MIN_PERIOD,
                                 MAX_PERIOD);
                }
                entry.period = static_cast<int>(*period);
            }
            if (fields.counter && entry.type == Type::HOTP) {
                const auto counter = number(*fields.counter, 0, std::numeric_limits<qint64>::max());
                if (!counter) throw problem(entry, QT_TRANSLATE_NOOP("Validation", "%1: the counter \"%2\" is not a whole number of 0 or more."), *fields.counter);
                entry.counter = *counter;
            }
        }

        // QUrlQuery leaves a plus as it is, and most other programs read it as a space.
        QString encoded(const QString &value) {
            return QString::fromLatin1(QUrl::toPercentEncoding(value));
        }

        // Protocol Buffers, as much of them as a transfer needs.
        class MessageWriter {
        public:
            MessageWriter &add(int field, quint64 value) {
                varint(field << 3);
                varint(value);
                return *this;
            }

            MessageWriter &add(int field, const QByteArray &value) {
                varint(field << 3 | 2);
                varint(value.size());
                bytes += value;
                return *this;
            }

            QByteArray bytes;

        private:
            void varint(quint64 value) {
                for (; value > 0x7f; value >>= 7) bytes += static_cast<char>(value | 0x80);
                bytes += static_cast<char>(value);
            }
        };

        class MessageReader {
        public:
            explicit MessageReader(QByteArrayView bytes) : m_rest(bytes) {}

            int field = 0;
            quint64 number = 0;
            QByteArrayView bytes;
            bool broken = false;

            bool next() {
                if (m_rest.isEmpty() || broken) return false;
                const auto tag = varint();
                field = static_cast<int>(tag >> 3);
                number = 0;
                bytes = {};
                switch (tag & 7) {
                    case 0: number = varint(); break;
                    case 1: take(8); break;
                    case 2: bytes = take(varint()); break;
                    case 5: take(4); break;
                    default: broken = true;
                }
                return !broken;
            }

        private:
            quint64 varint() {
                quint64 value = 0;
                for (int shift = 0; shift < 64; shift += 7) {
                    const auto byte = take(1);
                    if (broken) return 0;
                    value |= static_cast<quint64>(byte[0] & 0x7f) << shift;
                    if ((byte[0] & 0x80) == 0) return value;
                }
                broken = true;
                return 0;
            }

            QByteArrayView take(quint64 count) {
                if (broken || count > static_cast<quint64>(m_rest.size())) {
                    broken = true;
                    return {};
                }
                const auto taken = m_rest.first(static_cast<qsizetype>(count));
                m_rest = m_rest.sliced(static_cast<qsizetype>(count));
                return taken;
            }

            QByteArrayView m_rest;
        };

        // One account of a transfer. Its numbers: algorithm 1 SHA1, 2 SHA256, 3 SHA512, 4 MD5; digits 1 six, 2 eight; type 1 HOTP, 2 TOTP;
        // 0 is "not said" everywhere.
        std::optional<Entry> transferred(QByteArrayView bytes, QStringList &problems) {
            Entry entry;
            QByteArray key;
            quint64 algorithm = 0, digits = 0, type = 0;
            MessageReader message(bytes);
            while (message.next()) {
                switch (message.field) {
                    case 1: key = message.bytes.toByteArray(); break;
                    case 2: entry.name = QString::fromUtf8(message.bytes); break;
                    case 3: entry.issuer = QString::fromUtf8(message.bytes); break;
                    case 4: algorithm = message.number; break;
                    case 5: digits = message.number; break;
                    case 6: type = message.number; break;
                    case 7: entry.counter = static_cast<qint64>(message.number); break;
                    default: break;
                }
            }
            if (message.broken) return std::nullopt;
            if (entry.name.isEmpty()) entry.name = entry.issuer;

            const auto named = [](quint64 value, std::initializer_list<const char *> names) {
                return value < names.size() ? QString::fromLatin1(names.begin()[value]) : QString::number(value);
            };
            try {
                if (digits > 2) throw problem(entry, QT_TRANSLATE_NOOP("Validation", "%1: the digit count code %2 is not supported."), QString::number(digits));
                read(entry, {named(type, {"", "hotp", "totp"}), Base32Encode(key),
                             named(algorithm, {"", "SHA1", "SHA256", "SHA512", "MD5"}), digits == 2 ? u"8"_s : u"6"_s, {}, {}});
            } catch (const Problem &p) {
                problems << p.text;
                entry.secret.clear();
            }
            return entry;
        }

        QList<Entry> fromTransfer(const QUrl &url, QStringList &problems) {
            // A plus that some program did not encode may have become a space on the way.
            const auto data = QUrlQuery(url).queryItemValue(u"data"_s, QUrl::FullyDecoded).replace(u' ', u'+');
            const auto bytes = QByteArray::fromBase64(data.toLatin1());
            QList<Entry> entries;
            QStringList skipped;
            MessageReader message(bytes);
            while (message.next()) {
                if (message.field != 1) continue;
                const auto entry = transferred(message.bytes, skipped);
                if (!entry) message.broken = true;
                else if (!entry->secret.isEmpty()) entries << *entry;
            }
            if (message.broken || (entries.isEmpty() && skipped.isEmpty())) {
                problems << QObject::tr("Unreadable migration link");
                return {};
            }
            problems += skipped;
            return entries;
        }

        QList<Entry> fromLink(const QUrl &url, QStringList &problems) {
            const QUrlQuery query(url);
            const auto value = [&](const QString &name) -> std::optional<QString> {
                if (!query.hasQueryItem(name)) return std::nullopt;
                return query.queryItemValue(name, QUrl::FullyDecoded).trimmed();
            };
            // "Issuer:name", and the issuer once more in the query, where it counts for more.
            Entry entry;
            const auto label = url.path().sliced(url.path().startsWith(u'/') ? 1 : 0);
            const auto colon = label.indexOf(u':');
            entry.name = label.sliced(colon + 1).trimmed();
            entry.issuer = value(u"issuer"_s).value_or(QString());
            if (entry.issuer.isEmpty() && colon > 0) entry.issuer = label.first(colon).trimmed();
            if (entry.name.isEmpty()) entry.name = entry.issuer;
            try {
                read(entry, {url.host(), value(u"secret"_s).value_or(QString()), value(u"algorithm"_s), value(u"digits"_s), value(u"period"_s),
                             value(u"counter"_s)});
                return {entry};
            } catch (const Problem &p) {
                problems << p.text;
                return {};
            }
        }

        QList<Entry> fromJson(const QByteArray &json, QStringList &problems) {
            const auto document = QJsonDocument::fromJson(json);
            const auto items = document.isArray() ? document.array() : document.object()[u"otp"].toArray();
            if (items.isEmpty()) problems << QObject::tr("Not a readable OTP export");
            QList<Entry> entries;
            for (const auto item : items) {
                if (!item.isObject()) {
                    problems << ValidationText::tr("Skipped an item that is not an OTP entry.");
                    continue;
                }
                const auto object = item.toObject();
                // Other apps write a number either way.
                const auto value = [&](const char *name) -> std::optional<QString> {
                    const auto found = object.constFind(QLatin1StringView(name));
                    if (found == object.constEnd()) return std::nullopt;
                    if (found->isString()) return found->toString();
                    if (found->isDouble()) return QString::number(found->toDouble(), 'g', 17);
                    return u"?"_s;
                };
                Entry entry;
                entry.name = object[u"name"].toString();
                entry.issuer = object[u"issuer"].toString();
                try {
                    read(entry, {object[u"type"].toString(), object[u"secret"].toString(), object[u"algorithm"].toString(), value("digits"),
                                 value("period"), value("counter")});
                    entries << entry;
                } catch (const Problem &p) {
                    problems << p.text;
                }
            }
            return entries;
        }

        // One word, or groups of the same length as secrets are printed. Prose is made of the same letters, but not like that.
        bool looksLikeSecret(const QString &line) {
            static const QRegularExpression separators(u"[\\s-]+"_s);
            const auto groups = line.split(separators, Qt::SkipEmptyParts);
            return groups.size() == 1
                   || (groups[0].size() <= 8 && std::ranges::all_of(groups, [&](const QString &group) { return group.size() == groups[0].size(); }));
        }

        QList<Entry> fromText(const QString &line, QStringList &problems) {
            constexpr int leastBytes = 10;
            if (!looksLikeSecret(line)) {
                problems << QObject::tr("Not an otpauth link or secret: %1").arg(line.left(40));
                return {};
            }
            Entry entry;
            entry.secret = NormalizeSecret(line);
            if (entry.secret.isEmpty()) problems << ValidationText::tr("Skipped a secret that is not valid base32 (letters A-Z and digits 2-7).");
            else if (Base32Decode(entry.secret).size() < leastBytes) problems << ValidationText::tr("Skipped a base32 secret shorter than %1 characters.").arg(leastBytes * 8 / 5);
            else return {entry};
            return {};
        }

        qint64 timeOrNow(qint64 time) {
            return time < 0 ? QDateTime::currentSecsSinceEpoch() : time;
        }
    }

    QString AlgorithmToString(Algorithm algorithm) {
        return algorithm == Algorithm::SHA512 ? u"SHA512"_s : algorithm == Algorithm::SHA256 ? u"SHA256"_s : u"SHA1"_s;
    }

    Algorithm AlgorithmFromString(const QString &name, bool *ok) {
        const auto wanted = name.trimmed().toUpper().remove(u'-');
        if (ok != nullptr) *ok = true;
        for (const auto algorithm : {Algorithm::SHA1, Algorithm::SHA256, Algorithm::SHA512}) {
            if (wanted == AlgorithmToString(algorithm)) return algorithm;
        }
        if (ok != nullptr) *ok = wanted.isEmpty();
        return Algorithm::SHA1;
    }

    QString TypeToString(Type type) {
        return type == Type::HOTP ? u"hotp"_s : u"totp"_s;
    }

    Type TypeFromString(const QString &name, bool *ok) {
        const auto wanted = name.trimmed().toLower();
        const auto type = wanted == u"hotp" ? Type::HOTP : Type::TOTP;
        if (ok != nullptr) *ok = wanted.isEmpty() || wanted == TypeToString(type);
        return type;
    }

    QByteArray Base32Decode(const QString &text, bool *ok) {
        QByteArray bytes;
        quint32 bits = 0;
        int count = 0;
        if (ok != nullptr) *ok = false;
        for (const auto character : text) {
            if (character.isSpace() || u"-_="_s.contains(character)) continue;
            const auto value = QByteArrayView(letters).indexOf(character.toUpper().toLatin1());
            if (value < 0 || value > 31) return {};
            bits = bits << 5 | static_cast<quint32>(value);
            count += 5;
            if (count >= 8) {
                count -= 8;
                bytes += static_cast<char>(bits >> count);
            }
        }
        if (ok != nullptr) *ok = true;
        return bytes;
    }

    QString Base32Encode(const QByteArray &bytes) {
        QString text;
        for (qsizetype bit = 0; bit < bytes.size() * 8; bit += 5) {
            const auto byteAt = [&](qsizetype i) { return i < bytes.size() ? static_cast<quint8>(bytes[i]) : 0; };
            const int pair = byteAt(bit / 8) << 8 | byteAt(bit / 8 + 1);
            text += QLatin1Char(letters[pair >> (11 - bit % 8) & 31]);
        }
        return text;
    }

    QString NormalizeSecret(const QString &secret) {
        return Base32Encode(Base32Decode(secret));
    }

    QString Validate(const Entry &entry) {
        if (entry.secret.trimmed().isEmpty()) return QObject::tr("Secret is empty");
        bool ok = false;
        const auto key = Base32Decode(entry.secret, &ok);
        if (!ok) return QObject::tr("Secret is not valid base32");
        if (key.isEmpty()) return QObject::tr("Secret is too short");
        if (entry.digits < MIN_DIGITS || entry.digits > MAX_DIGITS) return QObject::tr("Digits must be between %1 and %2").arg(MIN_DIGITS).arg(MAX_DIGITS);
        if (entry.type == Type::TOTP && (entry.period < MIN_PERIOD || entry.period > MAX_PERIOD)) {
            return QObject::tr("Period must be between %1 and %2 seconds").arg(MIN_PERIOD).arg(MAX_PERIOD);
        }
        return {};
    }

    QString GenerateCode(const Entry &entry, qint64 time) {
        if (!Validate(entry).isEmpty()) return {};
        const auto step = qToBigEndian(entry.type == Type::HOTP ? entry.counter : timeOrNow(time) / entry.period);
        const auto hash = entry.algorithm == Algorithm::SHA512   ? QCryptographicHash::Sha512
                          : entry.algorithm == Algorithm::SHA256 ? QCryptographicHash::Sha256
                                                                 : QCryptographicHash::Sha1;
        const auto mac = QMessageAuthenticationCode::hash(QByteArrayView(reinterpret_cast<const char *>(&step), sizeof(step)),
                                                          Base32Decode(entry.secret), hash);
        // RFC 4226, 5.3: the last four bits say where to take 31 bits from.
        const auto taken = qFromBigEndian<quint32>(mac.constData() + (mac.back() & 0xf)) & 0x7fffffff;
        return QString::number(taken).rightJustified(entry.digits, u'0').right(entry.digits);
    }

    int SecondsRemaining(const Entry &entry, qint64 time) {
        if (entry.type == Type::HOTP || entry.period < MIN_PERIOD) return 0;
        return entry.period - static_cast<int>(timeOrNow(time) % entry.period);
    }

    QString ExportToLink(const Entry &entry) {
        const bool byCounter = entry.type == Type::HOTP;
        QString label = encoded(entry.name);
        if (!entry.issuer.isEmpty()) label.prepend(encoded(entry.issuer) + u':');
        QString link = u"otpauth://%1/%2?secret=%3"_s.arg(TypeToString(entry.type), label, encoded(entry.secret));
        if (!entry.issuer.isEmpty()) link += u"&issuer="_s + encoded(entry.issuer);
        link += u"&algorithm=%1&digits=%2"_s.arg(AlgorithmToString(entry.algorithm)).arg(entry.digits);
        return link + (byCounter ? u"&counter=%1"_s.arg(entry.counter) : u"&period=%1"_s.arg(entry.period));
    }

    QString ExportToMigrationLink(const QList<Entry> &entries) {
        MessageWriter message;
        for (const auto &entry : entries) {
            const auto key = Base32Decode(entry.secret);
            if (key.isEmpty()) continue;
            MessageWriter account;
            account.add(1, key).add(2, entry.name.toUtf8());
            if (!entry.issuer.isEmpty()) account.add(3, entry.issuer.toUtf8());
            account.add(4, static_cast<quint64>(entry.algorithm) + 1).add(5, entry.digits == 8 ? 2 : 1).add(6, entry.type == Type::HOTP ? 1 : 2);
            if (entry.type == Type::HOTP) account.add(7, static_cast<quint64>(entry.counter));
            message.add(1, account.bytes);
        }
        if (message.bytes.isEmpty()) return {};
        message.add(2, 1).add(3, 1).add(4, 0); // the version; part 0 of 1
        return u"otpauth-migration://offline?data="_s + encoded(QString::fromLatin1(message.bytes.toBase64()));
    }

    QByteArray ExportToJson(const QList<Entry> &entries) {
        QJsonArray items;
        for (const auto &entry : entries) {
            QJsonObject item{{u"name"_s, entry.name},
                             {u"secret"_s, entry.secret},
                             {u"algorithm"_s, AlgorithmToString(entry.algorithm)},
                             {u"type"_s, TypeToString(entry.type)},
                             {u"digits"_s, entry.digits}};
            if (!entry.issuer.isEmpty()) item[u"issuer"] = entry.issuer;
            if (entry.type == Type::HOTP) item[u"counter"] = entry.counter;
            else item[u"period"] = entry.period;
            items << item;
        }
        return QJsonDocument(QJsonObject{{u"version"_s, 1}, {u"otp"_s, items}}).toJson();
    }

    QList<Entry> ParseAny(const QString &text, QStringList *problems) {
        QStringList unused;
        auto &reasons = problems != nullptr ? *problems : unused;
        const auto all = text.trimmed();
        if (all.startsWith(u'{') || all.startsWith(u'[')) return fromJson(all.toUtf8(), reasons);

        QList<Entry> entries;
        for (const auto &part : all.split(u'\n')) {
            const auto line = part.trimmed();
            if (line.isEmpty()) continue;
            const QUrl url(line);
            if (line.startsWith(u"otpauth-migration://", Qt::CaseInsensitive)) entries += fromTransfer(url, reasons);
            else if (!line.startsWith(u"otpauth://", Qt::CaseInsensitive)) entries += fromText(line, reasons);
            else if (url.isValid()) entries += fromLink(url, reasons);
            else reasons << ValidationText::tr("An otpauth link could not be read.");
        }
        return entries;
    }
}
