// FenOsa · 2026-12-23 · GPL-3.0
#include <QHash>

#include <optional>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/outbounds/trusttunnel.h"
#include "include/validation/ValidationText.h"

// The links of the official client, tt://?<base64>: numbered values one after the other, as DEEP_LINK.md of TrustTunnel
// describes them in its second version.
namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        enum class DeepLinkTag : quint64 {
            Version = 0x00,
            HostName = 0x01,
            Address = 0x02,
            CustomSni = 0x03,
            UserName = 0x05,
            Password = 0x06,
            SkipVerification = 0x07,
            Certificate = 0x08,
            Protocol = 0x09,
            AntiDpi = 0x0a,
            ClientRandom = 0x0b,
            Name = 0x0c,
            Subscription = 0x0e,
            ClientRandomKey = 0x0f,
            TlsProfile = 0x10,
        };

        // The first two bits of a number say how long it is, as in QUIC.
        std::optional<quint64> takeQuicNumber(QByteArrayView &data) {
            if (data.isEmpty()) return {};
            const auto first = static_cast<quint8>(data.front());
            const qsizetype size = qsizetype(1) << (first >> 6);
            if (size > data.size()) return {};
            quint64 value = first & 0x3f;
            for (const auto byte : data.sliced(1, size - 1)) value = value << 8 | static_cast<quint8>(byte);
            data = data.sliced(size);
            return value;
        }

        class DeepLink {
        public:
            static DeepLink Read(const QString &payload) {
                const auto bytes = QByteArray::fromBase64(payload.toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
                DeepLink link;
                for (QByteArrayView rest = bytes; !rest.isEmpty();) {
                    const auto tag = takeQuicNumber(rest);
                    const auto size = tag ? takeQuicNumber(rest) : std::nullopt;
                    link.isWhole = size && *size <= static_cast<quint64>(rest.size());
                    if (!link.isWhole) break;
                    link.values[*tag] << rest.first(static_cast<qsizetype>(*size)).toByteArray();
                    rest = rest.sliced(static_cast<qsizetype>(*size));
                }
                return link;
            }

            // False when it breaks off.
            bool isWhole = true;

            [[nodiscard]] QList<QByteArray> all(DeepLinkTag tag) const { return values.value(static_cast<quint64>(tag)); }
            [[nodiscard]] bool has(DeepLinkTag tag) const { return !all(tag).isEmpty(); }
            [[nodiscard]] QByteArray bytes(DeepLinkTag tag) const { return has(tag) ? all(tag).last() : QByteArray(); }
            [[nodiscard]] QString text(DeepLinkTag tag) const { return QString::fromUtf8(bytes(tag)); }
            // Its first byte, 0 when there is none.
            [[nodiscard]] int number(DeepLinkTag tag) const { return bytes(tag).isEmpty() ? 0 : static_cast<quint8>(bytes(tag).front()); }

        private:
            QHash<quint64, QList<QByteArray>> values;
        };

        // The size of the certificate that DER data starts with, its head included.
        std::optional<qsizetype> certificateSize(QByteArrayView data) {
            if (data.size() < 2 || data.front() != 0x30) return {};
            const auto first = static_cast<quint8>(data.at(1));
            const qsizetype more = first & 0x80 ? first & 0x7f : 0;
            if (first == 0x80 || more > 4 || data.size() < 2 + more) return {};
            quint64 size = more == 0 ? first : 0;
            for (const auto byte : data.sliced(2, more)) size = size << 8 | static_cast<quint8>(byte);
            const auto whole = static_cast<quint64>(2 + more) + size;
            return whole <= static_cast<quint64>(data.size()) ? std::optional(static_cast<qsizetype>(whole)) : std::nullopt;
        }

        // Nothing when there is anything but certificates.
        QStringList pemFromDer(QByteArrayView data) {
            constexpr qsizetype width = 64;
            QStringList lines;
            while (!data.isEmpty()) {
                const auto size = certificateSize(data);
                if (!size) return {};
                const auto text = QString::fromLatin1(data.first(*size).toByteArray().toBase64());
                lines << u"-----BEGIN CERTIFICATE-----"_s;
                for (qsizetype at = 0; at < text.size(); at += width) lines << text.mid(at, width);
                lines << u"-----END CERTIFICATE-----"_s;
                data = data.sliced(*size);
            }
            return lines;
        }

        bool isKnownVersion(const DeepLink &link) {
            const auto bytes = link.bytes(DeepLinkTag::Version);
            QByteArrayView rest = bytes;
            const auto version = link.has(DeepLinkTag::Version) ? takeQuicNumber(rest) : 0;
            return version && *version <= 2;
        }

        bool isSubscriptionAddress(const QString &text) {
            return text.startsWith("https://"_L1);
        }

        void reportOnlySubscription(const QString &address) {
            QUrl shown(address);
            shown.setUserInfo({});
            ParseDiag::Error(u"subscription_url"_s,
                             ValidationText::tr("This link holds only a subscription address; add that address as a subscription, or ask your provider for a full link."),
                             shown.toString());
        }
    }

    bool trusttunnel::readDeepLink(const QString &payload) {
        using Tag = DeepLinkTag;
        const auto link = DeepLink::Read(payload);
        if (!link.isWhole || !isKnownVersion(link)) return false;

        const std::pair<Tag, QString *> texts[] = {{Tag::HostName, &tls.server_name}, {Tag::CustomSni, &custom_sni}, {Tag::UserName, &username},
                                                   {Tag::Password, &password}, {Tag::Name, &name}, {Tag::ClientRandom, &client_random},
                                                   {Tag::ClientRandomKey, &client_random_auth_key}};
        for (const auto &[tag, into] : texts) *into = link.text(tag);
        for (auto *text : {&custom_sni, &client_random, &client_random_auth_key}) *text = text->trimmed();
        // The official client prefers the key as well.
        if (!client_random_auth_key.isEmpty()) client_random.clear();

        tls.enabled = true;
        tls.insecure = link.number(Tag::SkipVerification) != 0;
        quic = link.number(Tag::Protocol) == 2;
        // That client then writes the greeting slowly, in several pieces.
        if (link.number(Tag::AntiDpi) != 0) tls.fragment = true;
        tls.certificate = pemFromDer(link.bytes(Tag::Certificate));
        if (link.has(Tag::Certificate) && tls.certificate.isEmpty()) return false;

        const auto addresses = link.all(Tag::Address);
        if (!addresses.isEmpty()) {
            const QUrl address("tt://"_L1 + QString::fromUtf8(addresses.first()));
            if (!address.isValid() || address.host().isEmpty()) return false;
            server = address.host(QUrl::FullyEncoded);
            server_port = address.port(443);
        }
        // The second version may name only the subscription, which lists the servers.
        const auto subscription = link.text(Tag::Subscription);
        if (link.has(Tag::Subscription) && !isSubscriptionAddress(subscription)) return false;
        if (link.has(Tag::TlsProfile) && !readDeepLinkProfile(link.bytes(Tag::TlsProfile))) return false;
        if (server.isEmpty() || tls.server_name.isEmpty() || username.isEmpty() || password.isEmpty()) {
            if (!subscription.isEmpty()) reportOnlySubscription(subscription);
            return false;
        }
        if (addresses.size() > 1) {
            const int others = static_cast<int>(addresses.size() - 1);
            ParseDiag::Warn(u"address"_s,
                            ValidationText::tr("The link lists %n more server address(es); only the first one was imported.", nullptr, others));
        }
        return true;
    }

    QString trusttunnel::DeepLinkSubscription(const QString &link) {
        const QUrl url(link);
        if (!url.isValid() || url.scheme() != "tt"_L1 || !url.host().isEmpty()) return {};
        const auto address = DeepLink::Read(url.query(QUrl::FullyEncoded)).text(DeepLinkTag::Subscription);
        return isSubscriptionAddress(address) ? address : QString();
    }
} // namespace Configs
