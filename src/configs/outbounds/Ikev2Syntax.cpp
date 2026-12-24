// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/Ikev2Syntax.h"

#include <QHash>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

#include "include/validation/Validation.h"
#include "include/validation/ValidationText.h"

namespace Configs::Checks {
    using namespace Qt::StringLiterals;

    namespace {
        // What an algorithm is good for in a proposal, as bits: a proposal is judged by all that it names.
        namespace Ikev2Kinds {
            enum : unsigned {
                Encryption = 1,
                SelfChecking = 2, // encryption that needs no integrity algorithm
                Integrity = 4,
                KeyDerivation = 8,
                KeyExchange = 16,
                NoKeyExchange = 32,
                QuantumSafe = 64,
                ShortSequence = 128,
            };
        }

        const QHash<QString, unsigned> &ikev2Algorithms() {
            static const auto table = [] {
                using namespace Ikev2Kinds;
                const QList<QPair<unsigned, QString>> kinds{
                    {Encryption, u"aes aes128 aes192 aes256"_s},
                    {SelfChecking, u"aes128gcm aes128gcm16 aes128gcm128 aes192gcm aes192gcm16 aes192gcm128 "
                                   u"aes256gcm aes256gcm16 aes256gcm128 chacha20poly1305"_s},
                    {Integrity, u"sha sha1 sha256 sha2_256 sha384 sha2_384 sha512 sha2_512"_s},
                    {KeyDerivation, u"prfsha1 prfsha256 prfsha384 prfsha512"_s},
                    {KeyExchange, u"modp1024 modp2048 modp3072 modp4096 ecp256 ecp384 ecp521 curve25519 x25519"_s},
                    {NoKeyExchange, u"none modpnone"_s},
                    {QuantumSafe, u"mlkem768 mlkem1024"_s},
                    {ShortSequence, u"noesn"_s},
                };
                QHash<QString, unsigned> all;
                for (const auto &[kind, names] : kinds) {
                    for (const auto &name : names.split(u' ')) all.insert(name, kind);
                }
                return all;
            }();
            return table;
        }

        QStringList ikev2Names(const QString &proposal) {
            return proposal.trimmed().toLower().split(u'-');
        }

        // "ke1_" to "ke7_" ask for one more key exchange on top of the first. Gives the method behind the mark.
        QString ikev2ExtraExchange(const QString &name) {
            const bool isExtra = name.size() > 4 && name.startsWith("ke"_L1) && name[2] >= u'1' && name[2] <= u'7' && name[3] == u'_';
            return isExtra ? name.sliced(4) : QString();
        }

        bool isIkev2PlainWord(const QString &text) {
            return !text.isEmpty() && std::ranges::all_of(text, [](QChar c) { return c > u' ' && c <= u'~'; });
        }

        // The parts of a distinguished name end at a comma or a plus, unless a backslash stands before it.
        QStringList ikev2NameParts(const QString &name) {
            QStringList parts{QString()};
            bool isEscaped = false;
            for (const QChar c : name) {
                if (!isEscaped && (c == u',' || c == u'+')) {
                    parts << QString();
                    continue;
                }
                parts.last() += c;
                isEscaped = !isEscaped && c == u'\\';
            }
            return parts;
        }

        bool isIkev2NamePart(const QString &part) {
            static const QStringList attributes{u"CN"_s, u"SN"_s, u"SERIALNUMBER"_s, u"C"_s, u"L"_s, u"ST"_s, u"STREET"_s, u"O"_s, u"OU"_s,
                                                u"T"_s, u"TITLE"_s, u"POSTALCODE"_s, u"GN"_s, u"GIVENNAME"_s, u"DC"_s, u"UID"_s, u"E"_s, u"EMAILADDRESS"_s};
            static const QRegularExpression objectId(u"^\\d+(\\.\\d+)+$"_s);
            const auto equals = part.indexOf(u'=');
            if (equals < 0) return false;
            const auto attribute = part.first(equals).trimmed();
            return attributes.contains(attribute, Qt::CaseInsensitive) || objectId.match(attribute).hasMatch();
        }
    }

    QString Ikev2Proposal(const QString &text, bool isForIke) {
        using namespace Ikev2Kinds;
        const auto &known = ikev2Algorithms();
        unsigned named = 0;
        for (const auto &name : ikev2Names(text)) {
            const auto kind = known.value(name);
            // Extra key exchanges do not stand in for the first one.
            const bool isExtra = known.value(ikev2ExtraExchange(name)) & (KeyExchange | NoKeyExchange | QuantumSafe);
            if (!kind && !isExtra) return ValidationText::tr("Unknown algorithm \"%1\".").arg(name);
            named |= kind;
        }

        if (!(named & (Encryption | SelfChecking))) return ValidationText::tr("Add an encryption algorithm, such as aes256gcm16.");
        if ((named & Encryption) && (named & SelfChecking)) return ValidationText::tr("AEAD and non-AEAD encryption algorithms cannot be combined.");
        if (!(named & (SelfChecking | Integrity))) return ValidationText::tr("Non-AEAD encryption needs an integrity algorithm, such as sha256.");
        if (!isForIke) return {};
        // Without an integrity algorithm there is nothing to take the key derivation from.
        if ((named & SelfChecking) && !(named & KeyDerivation)) return ValidationText::tr("Add a PRF, such as prfsha256.");
        if (named & ShortSequence) return ValidationText::tr("noesn applies only to ESP proposals.");
        if (!(named & (KeyExchange | QuantumSafe))) return ValidationText::tr("Add a key exchange method, such as curve25519.");
        if (named & QuantumSafe) return ValidationText::tr("ML-KEM can only be an additional key exchange here, as in ke1_mlkem768.");
        return {};
    }

    QString Ikev2WeakAlgorithm(const QString &proposal) {
        static const QStringList weak{u"sha"_s, u"sha1"_s, u"prfsha1"_s, u"modp1024"_s};
        for (const auto &name : ikev2Names(proposal)) {
            if (!weak.contains(name) && ikev2ExtraExchange(name) != "modp1024"_L1) continue;
            return ValidationText::tr("%1 is a weak algorithm; use it only for a server that needs it.").arg(name);
        }
        return {};
    }

    QString Ikev2Identity(const QString &text) {
        const auto value = text.trimmed();
        if (value.isEmpty() || value == "%null"_L1) return {};
        if (value.startsWith("dn:"_L1)) {
            const bool isGood = std::ranges::all_of(ikev2NameParts(value.sliced(3)), isIkev2NamePart);
            return isGood ? QString() : ValidationText::tr("Write the distinguished name as attribute=value pairs, as in dn:CN=vpn.example.com, O=Example.");
        }
        if (value.startsWith("@#"_L1)) {
            static const QRegularExpression bytes(u"^([0-9A-Fa-f]{2})+$"_s);
            return bytes.match(value.sliced(2)).hasMatch() ? QString() : ValidationText::tr("After @# write the key ID as an even number of hexadecimal digits.");
        }
        if (value.startsWith("@@"_L1)) return value.size() > 2 ? QString() : ValidationText::tr("Write the identity after @@.");

        const bool isMarkedName = value.startsWith(u'@');
        if (!isMarkedName && (value.contains(u'@') || Validation::Ip(value).isEmpty())) return {};
        const bool isGood = isIkev2PlainWord(isMarkedName ? value.sliced(1) : value);
        return isGood ? QString() : ValidationText::tr("Use a domain name of ASCII characters without spaces.");
    }
} // namespace Configs::Checks
