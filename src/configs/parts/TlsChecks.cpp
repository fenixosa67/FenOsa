// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/parts/TlsChecks.h"

#include <QHash>
#include <QRegularExpression>

#include <algorithm>
#include <functional>
#include <optional>

#include "include/base/Net.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    // CipherSuites() and InsecureCipherSuites() of Go's crypto/tls.
    const QStringList tlsSecureCipherSuites{
        u"TLS_AES_128_GCM_SHA256"_s, u"TLS_AES_256_GCM_SHA384"_s, u"TLS_CHACHA20_POLY1305_SHA256"_s,
        u"TLS_ECDHE_ECDSA_WITH_AES_128_CBC_SHA"_s, u"TLS_ECDHE_ECDSA_WITH_AES_256_CBC_SHA"_s,
        u"TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA"_s, u"TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA"_s,
        u"TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256"_s, u"TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384"_s,
        u"TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256"_s, u"TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384"_s,
        u"TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256"_s, u"TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256"_s,
    };
    const QStringList tlsInsecureCipherSuites{
        u"TLS_RSA_WITH_RC4_128_SHA"_s, u"TLS_RSA_WITH_3DES_EDE_CBC_SHA"_s, u"TLS_RSA_WITH_AES_128_CBC_SHA"_s,
        u"TLS_RSA_WITH_AES_256_CBC_SHA"_s, u"TLS_RSA_WITH_AES_128_CBC_SHA256"_s, u"TLS_RSA_WITH_AES_128_GCM_SHA256"_s,
        u"TLS_RSA_WITH_AES_256_GCM_SHA384"_s, u"TLS_ECDHE_ECDSA_WITH_RC4_128_SHA"_s, u"TLS_ECDHE_RSA_WITH_RC4_128_SHA"_s,
        u"TLS_ECDHE_RSA_WITH_3DES_EDE_CBC_SHA"_s, u"TLS_ECDHE_ECDSA_WITH_AES_128_CBC_SHA256"_s,
        u"TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA256"_s,
    };

    namespace {
        constexpr int kPinBytes = 32;

        // The base64 form of a hexadecimal SHA-256, with or without colons.
        std::optional<QString> pinFromHex(const QString &text) {
            static const QRegularExpression digits(u"^[0-9a-fA-F]{64}$"_s);
            const auto hex = text.trimmed().remove(u':');
            if (!digits.match(hex).hasMatch()) return {};
            return QString::fromLatin1(QByteArray::fromHex(hex.toLatin1()).toBase64());
        }

        // The blocks Go finds in PEM text.
        struct Pem {
            struct Block {
                QString label;
                bool isWhole = false;
            };
            QList<Block> blocks;
            bool hasTextBehind = false;

            explicit Pem(const QStringList &lines) {
                std::optional<QString> open;
                QString body;
                for (const auto &raw : lines.join(u'\n').split(u'\n')) {
                    const auto line = raw.trimmed();
                    if (!open) {
                        static const QRegularExpression start(u"^-----BEGIN (.+)-----$"_s);
                        if (const auto found = start.match(line); found.hasMatch()) {
                            open = found.captured(1);
                            body.clear();
                        } else if (!line.isEmpty() && !blocks.isEmpty()) {
                            hasTextBehind = true;
                        }
                    } else if (line == u"-----END "_s + *open + u"-----"_s) {
                        blocks.append({*open, Validation::Base64(body).isEmpty()});
                        open.reset();
                    } else if (!line.contains(u':')) {
                        // With a colon it is a header, such as "Proc-Type: 4,ENCRYPTED".
                        body += line;
                    }
                }
            }
        };

        QString cipherSuiteRule(const QString &name) {
            if (tlsSecureCipherSuites.contains(name)) return {};
            return tlsInsecureCipherSuites.contains(name)
                       ? ValidationText::tr("sing-box refuses this suite because Go lists it as insecure (CBC-SHA256, RC4, 3DES and RSA key exchange); only VLESS profiles running on Xray can use it.")
                       : ValidationText::tr("Unknown cipher suite. Use Go's names, for example TLS_AES_128_GCM_SHA256.");
        }

        QStringList accepted(const QStringList &names, const QString &field, const std::function<QString(const QString &)> &rule) {
            QStringList kept;
            for (const auto &name : names) {
                if (!name.isEmpty() && AcceptOptional(field, rule(name), name)) kept << name;
            }
            return kept;
        }

        // Xray also knows the names of uTLS itself, one for each version of a browser. The core has the current one.
        QString fingerprintFromUtls(const QString &name) {
            static const QHash<QString, QString> special{
                {u"hellogolang"_s, tlsUnsafeFingerprint},
                {u"randomizednoalpn"_s, u"randomized"_s},
                {u"hellorandomized"_s, u"randomized"_s},
                {u"hellorandomizedalpn"_s, u"randomized"_s},
                {u"hellorandomizednoalpn"_s, u"randomized"_s},
                {u"hellochrome_100_psk"_s, u"chrome_psk"_s},
                {u"hellochrome_112_psk_shuf"_s, u"chrome_psk_shuffle"_s},
                {u"hellochrome_114_padding_psk_shuf"_s, u"chrome_padding_psk_shuffle"_s},
                {u"hellochrome_115_pq"_s, u"chrome_pq"_s},
                {u"hellochrome_115_pq_psk"_s, u"chrome_pq_psk"_s},
                {u"hellochrome_120_pq"_s, u"chrome_pq"_s},
            };
            if (const auto known = special.value(name); !known.isEmpty()) return known;
            static const QRegularExpression browser(u"^hello(chrome|firefox|safari|ios|android|edge|360|qq)_"_s);
            return browser.match(name).captured(1);
        }

        QString withoutPadding(QString key) {
            while (key.endsWith(u'=')) key.chop(1);
            return key;
        }
    }

    bool HasText(const QStringList &lines) {
        return std::any_of(lines.cbegin(), lines.cend(), [](const QString &line) { return !line.trimmed().isEmpty(); });
    }

    QStringList splitCipherSuites(const QString &joined) {
        static const QRegularExpression between(u"[:,]"_s);
        QStringList names;
        for (const auto &part : joined.split(between)) {
            if (const auto name = part.trimmed(); !name.isEmpty()) names << name;
        }
        return names;
    }

    QStringList CertificatePinsFromHex(const QStringList &pins) {
        QStringList out;
        for (const auto &pin : pins) {
            if (const auto text = pin.trimmed(); !text.isEmpty()) out << pinFromHex(text).value_or(text);
        }
        return out;
    }

    QStringList CertificatePinsFromLink(const QString &joined, const QString &field) {
        QStringList out;
        for (const auto &part : joined.split(u',')) {
            const auto text = part.trimmed();
            if (text.isEmpty()) continue;
            if (const auto pin = pinFromHex(text)) out << *pin;
            else ParseDiag::Error(field, ValidationText::tr("Each pin must be a SHA-256 in hexadecimal (64 characters, colons allowed)."), text);
        }
        return out;
    }

    QString CertificatePinsToLink(const QStringList &pins) {
        QStringList out;
        for (const auto &pin : pins) {
            const auto bytes = QByteArray::fromBase64(pin.trimmed().toLatin1());
            if (bytes.size() == kPinBytes) out << QString::fromLatin1(bytes.toHex());
        }
        return out.join(u',');
    }

    QString ImportTlsFingerprint(const QString &name, const QString &field) {
        const auto text = name.trimmed(), lower = text.toLower();
        for (const auto &spelling : {text, lower}) {
            if (Checks::SingBoxFingerprint(spelling).isEmpty()) return spelling;
        }
        if (const auto known = fingerprintFromUtls(lower); !known.isEmpty()) return known;
        AcceptOptional(field, Checks::SingBoxFingerprint(text), text);
        return {};
    }

    QStringList ImportTlsCipherSuites(const QStringList &names, const QString &field) {
        return accepted(names, field, cipherSuiteRule);
    }

    QStringList ImportTlsCurves(const QStringList &names, const QString &field) {
        QStringList trimmed;
        for (const auto &name : names) trimmed << name.trimmed();
        return accepted(trimmed, field, Checks::TlsCurve);
    }

    QString ImportRealityPublicKey(const QString &key) {
        const auto text = key.trimmed(), bare = withoutPadding(text);
        const bool isBetter = !bare.isEmpty() && Checks::RealityPublicKey(bare).isEmpty();
        return isBetter ? bare : text;
    }

    bool IsClashNoFingerprint(const std::string &fingerprint) {
        return QString::fromStdString(fingerprint).trimmed().compare("none"_L1, Qt::CaseInsensitive) == 0;
    }

    namespace Checks {
        QString SingBoxFingerprint(const QString &name) {
            // uTLSClientHelloID of the core, and the word that turns uTLS off.
            static const QStringList known{
                QString(), u"chrome"_s, u"chrome_psk"_s, u"chrome_psk_shuffle"_s, u"chrome_padding_psk_shuffle"_s, u"chrome_pq"_s, u"chrome_pq_psk"_s,
                u"firefox"_s, u"edge"_s, u"safari"_s, u"360"_s, u"qq"_s, u"ios"_s, u"android"_s, u"random"_s, u"randomized"_s, u"custom"_s, tlsUnsafeFingerprint,
            };
            const auto text = name.trimmed();
            if (known.contains(text)) return {};
            return ValidationText::tr("Unknown fingerprint \"%1\". Use chrome, firefox, safari, ios, android, edge, 360, qq, random, randomized or unsafe.").arg(text);
        }

        QString TlsVersion(const QString &version) {
            return Validation::OneOf(version, {u"1.0"_s, u"1.1"_s, u"1.2"_s, u"1.3"_s});
        }

        QString TlsVersionOrder(const QString &lowest, const QString &highest) {
            const auto low = lowest.trimmed(), high = highest.trimmed();
            const bool areKnown = !low.isEmpty() && !high.isEmpty() && TlsVersion(low).isEmpty() && TlsVersion(high).isEmpty();
            // They sort as text.
            return areKnown && low > high ? ValidationText::tr("The minimum TLS version is above the maximum.") : QString();
        }

        QString TlsCipherSuites(const QStringList &names) {
            return Validation::EachItem(names.join(u','), Validation::Split::Comma, cipherSuiteRule);
        }

        QString TlsCurve(const QString &name) {
            return Validation::OneOf(name, {u"P256"_s, u"P384"_s, u"P521"_s, u"X25519"_s, u"X25519MLKEM768"_s}, Validation::Empty::Allowed, Qt::CaseInsensitive);
        }

        QString TlsSpoofMethod(const QString &method) {
            return Validation::OneOf(method, {QString(), u"wrong-sequence"_s, u"wrong-checksum"_s, u"wrong-ack"_s, u"wrong-md5"_s, u"wrong-timestamp"_s});
        }

        QString RealityPublicKey(const QString &key, bool isRequired) {
            const auto text = key.trimmed();
            if (text.isEmpty()) {
                return isRequired ? ValidationText::tr("REALITY needs the server's public key (43 characters, as printed by xray x25519).") : QString();
            }
            const auto wrong = [](const QString &spelling) { return Validation::Base64Key(spelling, kPinBytes, true, false); };
            const auto message = wrong(text);
            const bool isOnlyPadded = !message.isEmpty() && text.endsWith(u'=') && wrong(withoutPadding(text)).isEmpty();
            return isOnlyPadded ? ValidationText::tr("Remove the trailing = padding.") : message;
        }

        QString RealityShortId(const QString &id) {
            return Validation::Hex(id, 0, 16, true);
        }

        QString PemCertificates(const QStringList &lines) {
            if (!HasText(lines)) return {};
            const auto blocks = Pem(lines).blocks;
            const bool hasOne = std::any_of(blocks.cbegin(), blocks.cend(), [](const auto &block) { return block.isWhole && block.label == "CERTIFICATE"_L1; });
            return hasOne ? QString() : ValidationText::tr("Paste the certificate as PEM text, starting with -----BEGIN CERTIFICATE-----.");
        }

        QString PemPrivateKey(const QStringList &lines) {
            if (!HasText(lines)) return {};
            const auto blocks = Pem(lines).blocks;
            // Go looks at the first key only: "PRIVATE KEY", "RSA PRIVATE KEY" and so on.
            const auto key = std::find_if(blocks.cbegin(), blocks.cend(), [](const auto &block) { return (u' ' + block.label).endsWith(" PRIVATE KEY"_L1); });
            return key != blocks.cend() && key->isWhole ? QString() : ValidationText::tr("Paste the private key as PEM text, starting with -----BEGIN PRIVATE KEY-----.");
        }

        QString CertificatePins(const QStringList &pins) {
            return Validation::EachItem(pins.join(u'\n'), Validation::Split::Newline, [](const QString &pin) {
                return pinFromHex(pin) ? ValidationText::tr("This is a hexadecimal SHA-256; write it in base64 (44 characters ending in =).")
                                       : Validation::Base64Key(pin, kPinBytes);
            });
        }

        QString EchConfig(const QStringList &lines) {
            if (!HasText(lines)) return {};
            const Pem pem(lines);
            // The core wants this one block and nothing behind it.
            const bool isUsable = pem.blocks.size() == 1 && pem.blocks.first().isWhole && pem.blocks.first().label == "ECH CONFIGS"_L1 && !pem.hasTextBehind;
            return isUsable ? QString() : ValidationText::tr("Paste the ECH config list as base64, or as one -----BEGIN ECH CONFIGS----- block.");
        }

        QString RealityConflict(bool hasEch, bool hasNoSni, bool isInsecure, bool isSpoofing) {
            if (hasEch) return ValidationText::tr("Reality cannot be combined with ECH.");
            if (hasNoSni && !isInsecure) return ValidationText::tr("Reality cannot be used with Disable SNI.");
            if (isSpoofing) return ValidationText::tr("Reality cannot be combined with TLS spoof.");
            return {};
        }

        QString PinsWithCertificate(bool hasPins, bool hasCertificate) {
            return hasPins && hasCertificate ? ValidationText::tr("A custom certificate cannot be combined with certificate pins; keep only one of them.") : QString();
        }

        QString ClientCertificatePair(bool hasCertificate, bool hasKey) {
            return hasCertificate != hasKey ? ValidationText::tr("Set the client certificate and the client key together.") : QString();
        }

        QString SpoofServerName(const QString &spoof, const QString &sentName, bool hasNoSni) {
            const auto fake = spoof.trimmed();
            if (fake.isEmpty()) return {};
            if (hasNoSni) return ValidationText::tr("TLS spoof needs an SNI. Turn off Disable SNI, or set TLS Spoof to Off.");
            // An address is never sent as a name.
            const auto name = sentName.trimmed();
            const bool isBracketed = name.startsWith(u'[') && name.endsWith(u']');
            if (name.isEmpty() || Validation::Ip(isBracketed ? name.sliced(1, name.size() - 2) : name).isEmpty()) {
                return ValidationText::tr("TLS spoof needs a domain name as the SNI. Enter one in SNI, or set TLS Spoof to Off.");
            }
            return fake.compare(name, Qt::CaseInsensitive) == 0 ? ValidationText::tr("The spoof SNI must differ from the real SNI.") : QString();
        }

        QString SpoofIgnored(bool isSpoofing, bool hasUtls, bool isFragmenting, bool isFragmentingRecords) {
            const bool isSkipped = isSpoofing && hasUtls && (isFragmenting || isFragmentingRecords);
            return isSkipped ? ValidationText::tr("TLS spoof is skipped while TLS fragment or record fragment is on with a uTLS fingerprint.") : QString();
        }
    }
} // namespace Configs
