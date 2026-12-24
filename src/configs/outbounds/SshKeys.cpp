// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/SshKeys.h"

#include <QRegularExpression>
#include <QtEndian>

#include <algorithm>

#include "include/base/Text.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/parts/Wire.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        constexpr auto openSshLabel = "OPENSSH PRIVATE KEY"_L1;

        std::optional<QByteArray> fromStrictBase64(const QString &text) {
            const auto decoded = QByteArray::fromBase64Encoding(text.toLatin1(), QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors);
            return decoded ? std::optional(decoded.decoded) : std::nullopt;
        }

        bool isPaddedBase64(const QString &text) {
            return !text.isEmpty() && text.size() % 4 == 0 && fromStrictBase64(text).has_value();
        }

        QString withoutSpaces(QString text) {
            return text.removeIf([](QChar c) { return c.isSpace(); });
        }

        QString armored(const QString &label, const QString &body) {
            return "-----BEGIN %1-----\n%2\n-----END %1-----\n"_L1.arg(label, body);
        }

        // A block that lost its line breaks gets them back. "Proc-Type: 4,ENCRYPTED" and its like stay on one line.
        QString withLineBreaks(const QString &body) {
            QStringList lines;
            for (const auto &word : body.split(u' ', Qt::SkipEmptyParts)) {
                if (!lines.isEmpty() && lines.last().endsWith(u':')) lines.last() += u' ' + word;
                else lines << word;
            }
            return lines.join(u'\n');
        }

        // Between the lines of a block's head, which have a colon, the core wants nothing but base64.
        bool isBodyOfKey(const QString &body) {
            auto lines = body.split(u'\n');
            lines.removeIf([](const QString &line) { return line.contains(u':'); });
            return isPaddedBase64(withoutSpaces(lines.join(QString())));
        }

        // The private key within a text, or nothing.
        QString pemWithin(QString text) {
            static const QRegularExpression block(u"-----BEGIN ([A-Z0-9 ]*PRIVATE KEY)-----(.*?)-----END \\1-----"_s, QRegularExpression::DotMatchesEverythingOption);
            text.replace("\r\n"_L1, "\n"_L1).replace(u'\r', u'\n');
            const auto found = block.match(text);
            if (!found.hasMatch()) return {};
            auto body = found.captured(2).trimmed();
            if (!body.contains(u'\n')) body = withLineBreaks(body.simplified());
            return isBodyOfKey(body) ? armored(found.captured(1), body) : QString();
        }

        // PEM, base64 of it, or an OpenSSH key without the lines around it.
        QString privateKeyFrom(const QString &text) {
            if (const auto pem = pemWithin(text); !pem.isEmpty()) return pem;
            const auto packed = withoutSpaces(text);
            auto bytes = DecodeB64IfValid(packed);
            if (bytes.isEmpty()) bytes = DecodeB64IfValid(packed, QByteArray::Base64UrlEncoding);
            if (bytes.startsWith("openssh-key-v1"_ba + '\0')) return armored(openSshLabel, QString::fromLatin1(bytes.toBase64()));
            return pemWithin(QString::fromUtf8(bytes));
        }

        // Some programs put the lines of keys into one text, by commas. A comma inside a line, as between two hosts, has no key type after it.
        QStringList hostKeyLines(const QString &text) {
            static const QRegularExpression separator(u"[\\r\\n]+|,(?=\\s*(?:ssh-|ecdsa-|sk-|rsa-))"_s);
            QStringList lines;
            for (const auto &line : text.split(separator)) {
                if (const auto key = line.trimmed(); !key.isEmpty()) lines << key;
            }
            return lines;
        }

        // "type base64 …", where the same type stands inside the key, behind its length.
        bool isPublicKey(const QString &text) {
            const auto words = text.simplified().split(u' ');
            if (words.size() < 2 || !isPaddedBase64(words.at(1))) return false;
            const auto key = fromStrictBase64(words.at(1)).value_or(QByteArray());
            if (key.size() < 4) return false;
            const auto length = qFromBigEndian<quint32>(key.constData());
            return length > 0 && length <= quint32(key.size() - 4) && QString::fromLatin1(key.sliced(4, length)) == words.at(0);
        }

        // Where the options or hosts before a key end: at the first space outside of quotes.
        qsizetype endOfOptions(const QString &line) {
            bool isQuoted = false;
            for (qsizetype i = 0; i < line.size(); ++i) {
                const auto c = line.at(i);
                if (!isQuoted && (c == u' ' || c == u'\t')) return i;
                if (c == u'"' && (i == 0 || line.at(i - 1) != u'\\')) isQuoted = !isQuoted;
            }
            return line.size();
        }
    }

    namespace SshKeys {
        QString PrivateFromLink(const Wire::LinkIn &link, const QString &key) {
            for (const auto &text : queryValueDecodings(link.query(), key, false)) {
                if (const auto found = privateKeyFrom(text); !found.isEmpty()) return found;
            }
            // The core would not start with it.
            ParseDiag::Warn(key, ValidationText::tr("The private key is neither a PEM block nor base64 of one, so it was ignored."));
            return {};
        }

        QStringList HostFromLink(const Wire::LinkIn &link, const QString &key) {
            static const QRegularExpression plainText(u"^(?:ssh-|ecdsa-|sk-)|[\\s,]"_s);
            const auto literal = link.text(key).trimmed();
            if (!plainText.match(literal).hasMatch()) return FromLinkList(literal, key);
            // Whether a plus is a space or a part of the key shows only when the key is looked at.
            for (const auto &text : queryValueDecodings(link.query(), key, false)) {
                const auto lines = hostKeyLines(text);
                if (std::all_of(lines.begin(), lines.end(), [](const QString &line) { return Checks::SshHostKey(line).isEmpty(); })) return lines;
            }
            return hostKeyLines(literal);
        }

        QStringList FromLinkList(const QString &text, const QString &key) {
            QStringList items;
            for (const auto &packed : text.split(u'-', Qt::SkipEmptyParts)) {
                const auto item = fromStrictBase64(packed.leftJustified((packed.size() + 3) / 4 * 4, u'='));
                if (item && !item->isEmpty()) items << QString::fromUtf8(*item).trimmed();
                else ParseDiag::Warn(key, ValidationText::tr("An entry that is not valid base64 was ignored."), packed);
            }
            items.removeAll(QString());
            return items;
        }

        QString ToLinkList(const QStringList &items) {
            QStringList packed;
            for (const auto &item : items) packed << QString::fromLatin1(item.toUtf8().toBase64(QByteArray::OmitTrailingEquals));
            return packed.join(u'-');
        }

        QString PrivateFromJson(const QJsonValue &value) {
            return value.isArray() ? JsonStringList(value, u"private_key"_s).join(u'\n') : value.toString();
        }

        void DropEmpty(QStringList &items) {
            for (auto &item : items) item = item.trimmed();
            items.removeAll(QString());
        }

        void Check(const Login &login, const QString &prefix, Validation::Issues &into) {
            using Validation::Severity;
            const auto report = [&](Severity severity, const char *field, const QString &message, const QString &value = {}) {
                if (!message.isEmpty()) into.append({severity, prefix + QLatin1StringView(field), message, value});
            };
            report(Severity::Warning, "auth", Checks::SshAuthentication(login.password, login.privateKey, login.privateKeyPath));
            report(Severity::Error, "private_key", Checks::SshPrivateKey(login.privateKey));
            report(Severity::Warning, "private_key", Checks::SshKeySources(login.privateKey, login.privateKeyPath));
            for (const auto &key : login.hostKeys) {
                const auto message = Checks::SshHostKey(key);
                report(Severity::Error, "host_key", message, key);
                if (!message.isEmpty()) break;
            }
            report(Severity::Warning, "client_version", Checks::SshClientVersion(login.clientVersion), login.clientVersion);
        }
    }

    namespace Checks {
        QString SshPrivateKey(const QString &text) {
            static const QRegularExpression publicKey(u"^(\\S+\\s+)?(ssh-|ecdsa-sha2-|sk-)\\S+\\s+AAAA"_s);
            const auto key = text.trimmed();
            if (key.isEmpty() || (key.contains("-----BEGIN "_L1) && key.contains("PRIVATE KEY-----"_L1))) return {};
            if (publicKey.match(key).hasMatch()) {
                return ValidationText::tr("This is a public key; paste the private key, the block that starts with -----BEGIN and ends with PRIVATE KEY-----.");
            }
            if (key.startsWith("PuTTY-User-Key-File"_L1)) return ValidationText::tr("PuTTY keys are not supported; export the key in OpenSSH format with PuTTYgen.");
            return ValidationText::tr("Not a private key: paste the whole block from -----BEGIN to the PRIVATE KEY----- line.");
        }

        QString SshHostKey(const QString &line) {
            const auto key = line.trimmed();
            if (isPublicKey(key) || isPublicKey(key.sliced(endOfOptions(key)))) return {};
            return ValidationText::tr("Use the server's public key line, for example ssh-ed25519 AAAAC3Nza... as printed by ssh-keyscan.");
        }

        QString SshClientVersion(const QString &text) {
            const auto version = text.trimmed();
            const bool isUsual = version.isEmpty() || version.startsWith("SSH-2.0-"_L1);
            return isUsual ? QString() : ValidationText::tr("Servers expect a version starting with SSH-2.0-, for example SSH-2.0-OpenSSH_9.6.");
        }

        QString SshAuthentication(const QString &password, const QString &privateKey, const QString &privateKeyPath) {
            const bool hasAny = !password.isEmpty() || !privateKey.trimmed().isEmpty() || !privateKeyPath.trimmed().isEmpty();
            if (hasAny) return {};
            return ValidationText::tr("Without a password or a private key, only a server that allows logging in without authentication accepts this profile.");
        }

        QString SshKeySources(const QString &privateKey, const QString &privateKeyPath) {
            const bool hasBoth = !privateKey.trimmed().isEmpty() && !privateKeyPath.trimmed().isEmpty();
            return hasBoth ? ValidationText::tr("Both a pasted key and a key file are set; the pasted key is used.") : QString();
        }
    }
} // namespace Configs
