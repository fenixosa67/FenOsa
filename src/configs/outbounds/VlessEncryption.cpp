// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/VlessEncryption.h"

#include <QStringList>

#include <algorithm>
#include <optional>

#include "include/validation/Validation.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // Shorter parts than this are paddings.
        constexpr int kShortestKey = 20;
        // A record of 18 bytes for the length and one of 17 for the smallest padding; a record holds 65535 at most.
        constexpr qint64 kLeastPadding = 18 + 17, kMostPadding = 18 + 65535;

        // The key is a row of numbers of 12 bits, two in three bytes, that all have to be below the modulus of ML-KEM (FIPS 203).
        bool isMlKem768Key(const QByteArray &key) {
            constexpr int modulus = 3329, packedNumbers = 1152;
            const auto byte = [&key](int at) { return static_cast<int>(static_cast<uchar>(key.at(at))); };
            for (int at = 0; at < packedNumbers; at += 3) {
                const int first = byte(at) | (byte(at + 1) & 0x0F) << 8;
                const int second = byte(at + 1) >> 4 | byte(at + 2) << 4;
                if (first >= modulus || second >= modulus) return false;
            }
            return true;
        }

        QString keyProblem(const QString &key) {
            if (Validation::Base64Key(key, 32, true, false).isEmpty()) return {};
            if (!Validation::Base64Key(key, 1184, true, false).isEmpty()) {
                return ValidationText::tr("Each key in the string must be URL-safe base64 of 32 or 1184 bytes, without padding.");
            }
            if (isMlKem768Key(QByteArray::fromBase64(key.trimmed().toLatin1(), QByteArray::Base64UrlEncoding))) return {};
            return ValidationText::tr("A 1184-byte key in the string is not a valid ML-KEM-768 key: copy the string from the server again.");
        }

        // Digits with or without a plus.
        std::optional<qint64> paddingNumber(QStringView text) {
            if (text.startsWith(u'+')) text = text.sliced(1);
            const bool isNumber = !text.isEmpty() && std::ranges::all_of(text, [](QChar c) { return c >= u'0' && c <= u'9'; });
            bool isInRange = false;
            const auto number = text.toLongLong(&isInRange);
            return isNumber && isInRange ? std::optional(number) : std::nullopt;
        }

        // Each is "chance-least-most", in turn for the length of a padding and for the pause after it.
        QString paddingProblem(const QStringList &paddings) {
            qint64 total = 0;
            for (qsizetype i = 0; i < paddings.size(); ++i) {
                const auto fields = paddings[i].split(u'-');
                const auto field = [&fields](int at) { return at < fields.size() ? paddingNumber(fields[at]) : std::nullopt; };
                const auto chance = field(0), least = field(1), most = field(2);
                if (!chance || !least || !most) return ValidationText::tr("Each padding part must be three numbers joined by dashes, like 100-111-1111.");
                if (i == 0 && (*chance < 100 || std::min(*least, *most) < kLeastPadding)) {
                    return ValidationText::tr("The first padding part needs a chance of at least 100 and lengths of at least 35, like 100-111-1111.");
                }
                // Cut short, so that no row of huge numbers can overflow.
                if (i % 2 == 0) total = std::min(total + std::min(std::max(*least, *most), kMostPadding + 1), kMostPadding + 1);
            }
            return total > kMostPadding ? ValidationText::tr("The padding lengths can add up to more than 65553 bytes.") : QString();
        }
    }

    QString Checks::XrayVlessEncryption(const QString &encryption) {
        if (encryption.isEmpty()) return ValidationText::tr("Write none when the server does not use VLESS encryption.");
        if (encryption == "none"_L1) return {};
        const auto parts = encryption.split(u'.');
        if (parts.size() < 4 || parts[0] != "mlkem768x25519plus"_L1) {
            return ValidationText::tr("Must be none, or the mlkem768x25519plus string the server gives.");
        }
        if (!QStringList{u"native"_s, u"xorpub"_s, u"random"_s}.contains(parts[1])) {
            return ValidationText::tr("The part after mlkem768x25519plus must be native, xorpub or random.");
        }
        if (parts[2] != "1rtt"_L1 && parts[2] != "0rtt"_L1) return ValidationText::tr("The part after the mode must be 1rtt or 0rtt.");

        // Xray adds up the lengths of all paddings and cuts that much off the front.
        const auto isKey = [](const QString &part) { return part.size() >= kShortestKey; };
        const auto firstKey = std::find_if(parts.begin() + 3, parts.end(), isKey);
        for (auto part = firstKey; part != parts.end(); ++part) {
            const auto problem = isKey(*part) ? keyProblem(*part) : ValidationText::tr("Put the padding parts before the keys.");
            if (!problem.isEmpty()) return problem;
        }
        if (firstKey == parts.end()) return ValidationText::tr("The string has no key: copy the whole string the server gives.");
        return paddingProblem(QStringList(parts.begin() + 3, firstKey));
    }
}
