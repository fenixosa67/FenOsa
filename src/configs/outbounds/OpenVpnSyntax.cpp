// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/OpenVpnSyntax.h"

#include <QRegularExpression>
#include <QSet>

#include "include/validation/Validation.h"
#include "include/validation/ValidationText.h"

// The names are those of sing-openvpn, which refuses every other one.
namespace Configs::Checks {
    using namespace Qt::StringLiterals;

    namespace {
        // A block cipher with one of these endings, such as AES-256-CBC.
        bool isBlockCipher(const QString &name, const QStringList &modes) {
            static const QSet<QString> blocks{
                u"BF"_s, u"CAST5"_s, u"DES"_s, u"DES-EDE"_s, u"DES-EDE3"_s, u"SEED"_s, u"SM4"_s, u"AES-128"_s, u"AES-192"_s, u"AES-256"_s,
                u"ARIA-128"_s, u"ARIA-192"_s, u"ARIA-256"_s, u"CAMELLIA-128"_s, u"CAMELLIA-192"_s, u"CAMELLIA-256"_s,
            };
            const auto dash = name.lastIndexOf(u'-');
            return dash > 0 && blocks.contains(name.first(dash)) && modes.contains(name.sliced(dash + 1));
        }

        bool isStaticCipher(const QString &name) {
            return name == "NONE"_L1 || isBlockCipher(name, {u"CBC"_s});
        }

        bool isDataCipher(const QString &name) {
            static const QSet<QString> sealing{u"AES-128-GCM"_s, u"AES-192-GCM"_s, u"AES-256-GCM"_s, u"CHACHA20-POLY1305"_s};
            return isStaticCipher(name) || sealing.contains(name) || isBlockCipher(name, {u"CFB"_s, u"OFB"_s});
        }

        // The suites of TLS 1.2, each under the name that OpenSSL has for it and under the one of the standard.
        QSet<QString> tlsSuites() {
            enum Exchange { Rsa = 1, EcdheEcdsa = 2, EcdheRsa = 4, Every = 7 };
            const struct { int bit; QLatin1String openSsl, standard; } exchanges[]{
                {Rsa, ""_L1, "TLS_RSA_WITH_"_L1},
                {EcdheEcdsa, "ECDHE-ECDSA-"_L1, "TLS_ECDHE_ECDSA_WITH_"_L1},
                {EcdheRsa, "ECDHE-RSA-"_L1, "TLS_ECDHE_RSA_WITH_"_L1},
            };
            const struct { int goesWith; QLatin1String openSsl, standard; } ciphers[]{
                {Every, "RC4-SHA"_L1, "RC4_128_SHA"_L1},
                {Rsa | EcdheRsa, "DES-CBC3-SHA"_L1, "3DES_EDE_CBC_SHA"_L1},
                {Every, "AES128-SHA"_L1, "AES_128_CBC_SHA"_L1},
                {Every, "AES256-SHA"_L1, "AES_256_CBC_SHA"_L1},
                {Every, "AES128-SHA256"_L1, "AES_128_CBC_SHA256"_L1},
                {Every, "AES128-GCM-SHA256"_L1, "AES_128_GCM_SHA256"_L1},
                {Every, "AES256-GCM-SHA384"_L1, "AES_256_GCM_SHA384"_L1},
                {EcdheEcdsa | EcdheRsa, "CHACHA20-POLY1305"_L1, "CHACHA20_POLY1305_SHA256"_L1},
            };
            QSet<QString> names;
            for (const auto &exchange : exchanges) {
                for (const auto &cipher : ciphers) {
                    if (cipher.goesWith & exchange.bit) names << exchange.openSsl + cipher.openSsl << exchange.standard + cipher.standard;
                }
            }
            return names;
        }

        // `complaint` has a place for the name that is not known.
        QString unknownInList(const QString &list, const QSet<QString> &known, const QString &complaint) {
            if (list.isEmpty()) return {};
            for (const auto &name : list.split(u':')) {
                if (name.isEmpty()) return ValidationText::tr("Remove the empty entry between two colons.");
                if (!known.contains(name)) return complaint.arg(name);
            }
            return {};
        }

        QString openVpnTime(const QString &time, bool wholeSeconds) {
            constexpr qint64 second = 1'000'000'000;
            if (const auto problem = Validation::Duration(time, {.wholeSeconds = wholeSeconds}); !problem.isEmpty()) return problem;
            const auto length = Validation::ParseDurationNs(time.trimmed()).value_or(0);
            return length > 0 && length < second ? ValidationText::tr("Must be 0 or at least 1s.") : QString();
        }
    }

    QString OpenVPNCipherName(const QString &name) {
        const auto cipher = name.trimmed().toUpper();
        if (cipher.isEmpty() || isDataCipher(cipher)) return {};
        return cipher.contains(u':') ? ValidationText::tr("Separate the ciphers with commas, not colons.")
                                     : ValidationText::tr("Not an OpenVPN cipher name. Use a name such as AES-256-GCM, CHACHA20-POLY1305 or AES-256-CBC.");
    }

    QString OpenVPNStaticCipher(const QString &name) {
        const auto cipher = name.trimmed().toUpper();
        if (isStaticCipher(cipher) || !isDataCipher(cipher)) return {};
        return ValidationText::tr("Static key mode supports only the CBC ciphers, such as AES-256-CBC, and NONE.");
    }

    QString OpenVPNDigest(const QString &name) {
        return Validation::OneOf(name.trimmed().toUpper(), {u"SHA1"_s, u"SHA224"_s, u"SHA256"_s, u"SHA384"_s, u"SHA512"_s, u"RIPEMD160"_s, u"MD5"_s, u"NONE"_s});
    }

    QString OpenVPNNormalizeTlsCipher(const QString &list) {
        auto names = list.trimmed().split(u':');
        for (auto &name : names) {
            const auto capitals = name.toUpper();
            if (capitals.startsWith("TLS-"_L1) && capitals.contains("-WITH-"_L1)) name = QString(capitals).replace(u'-', u'_');
        }
        return names.join(u':');
    }

    QString OpenVPNTlsCipher(const QString &list) {
        static const auto known = tlsSuites();
        return unknownInList(OpenVPNNormalizeTlsCipher(list), known,
                             ValidationText::tr("\"%1\" is not a TLS 1.2 cipher suite the core supports, for example ECDHE-RSA-AES256-GCM-SHA384."));
    }

    QString OpenVPNTlsGroups(const QString &list) {
        static const QSet<QString> known{
            u"X25519"_s, u"CURVE25519"_s, u"P-256"_s, u"NISTP256"_s, u"SECP256R1"_s, u"PRIME256V1"_s,
            u"P-384"_s, u"NISTP384"_s, u"SECP384R1"_s, u"P-521"_s, u"NISTP521"_s, u"SECP521R1"_s,
        };
        return unknownInList(list.trimmed().toUpper(), known,
                             ValidationText::tr("\"%1\" is not a TLS group the core supports. Use X25519, P-256, P-384 or P-521, separated by colons."));
    }

    QString OpenVPNNormalizeFingerprint(const QString &line) {
        QString digits;
        for (const auto c : line) {
            if (c != u':' && !c.isSpace()) digits += c.toLower();
        }
        return digits;
    }

    QString OpenVPNFingerprint(const QString &line) {
        static const QRegularExpression sha256(u"\\A(?:[0-9a-f]{64})?\\z"_s);
        if (OpenVPNNormalizeFingerprint(line).contains(sha256)) return {};
        return ValidationText::tr("Use the certificate's SHA-256 fingerprint: 64 hexadecimal characters, colons allowed.");
    }

    QString OpenVPNKeyUsage(const QString &item) {
        const bool isGood = Validation::Hex(item, 1, 16, false).isEmpty();
        return isGood ? QString() : ValidationText::tr("Use a hexadecimal key usage value such as a0 or 88.");
    }

    QString OpenVPNExtendedKeyUsage(const QString &text) {
        // The purposes that OpenSSL has a name for; the rest are known by number.
        static const QSet<QString> purposes{
            u"server"_s, u"client"_s, u"TLS Web Server Authentication"_s, u"TLS Web Client Authentication"_s, u"Any Extended Key Usage"_s,
            u"Code Signing"_s, u"E-mail Protection"_s, u"OCSP Signing"_s, u"Time Stamping"_s, u"IPSec End System"_s, u"IPSec Tunnel"_s, u"IPSec User"_s,
            u"Microsoft Server Gated Crypto"_s, u"Netscape Server Gated Crypto"_s, u"Microsoft Commercial Code Signing"_s, u"Microsoft Individual Code Signing"_s,
        };
        static const QRegularExpression number(u"\\A[0-9]{1,9}(?:\\.[0-9]{1,9})+\\z"_s);
        const auto usage = text.trimmed();
        if (usage.isEmpty() || purposes.contains(usage) || usage.contains(number)) return {};
        return ValidationText::tr("Use a name such as TLS Web Server Authentication or an OID such as 1.3.6.1.5.5.7.3.1.");
    }

    QString OpenVPNFragment(const QString &bytes) {
        if (const auto problem = Validation::Int(bytes, 0, 65535); !problem.isEmpty()) return problem;
        const auto size = Validation::ToInt(bytes).value_or(0);
        return size > 0 && size < 68 ? ValidationText::tr("Must be 0 (off) or at least 68.") : QString();
    }

    QString OpenVPNReplayWindow(const QString &packets) {
        return Validation::Int(packets, 0, 65536);
    }

    QString OpenVPNReplayWindowTime(const QString &time) {
        return Validation::Duration(time, {.wholeSeconds = true, .maxNs = 600'000'000'000});
    }

    QString OpenVPNInterval(const QString &time) {
        return openVpnTime(time, false);
    }

    QString OpenVPNPingInterval(const QString &time) {
        return openVpnTime(time, true);
    }
} // namespace Configs::Checks
