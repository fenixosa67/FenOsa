// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/common/utils.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>

#include <algorithm>
#include <iterator>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/xrayStreamSetting.h"
#include "include/database/Choices.h"
#include "include/database/DatabaseManager.h"
#include "include/validation/ValidationText.h"

// Which of the two cores runs a server that came as a link, and what the other one would have done differently.
namespace Configs {
    using namespace Qt::StringLiterals;

    bool useXrayVless(const VlessTraits &traits) {
        const auto &network = traits.transport;
        // Our Xray profiles do not have the others, which sing-box may know. Only what sing-box lacks altogether outweighs that.
        if (!network.isEmpty() && !XrayNetworks.contains(network)) return traits.xrayOnly;
        // Even where Xray is going to refuse it: it says why, and sing-box has no mKCP at all.
        if (network == "kcp"_L1) return true;
        if (traits.xrayOnly) return true;
        // sing-box runs REALITY over some networks that Xray refuses.
        if (traits.reality && !Checks::XrayRealityNetwork(u"reality"_s, network).isEmpty()) return false;
        if (traits.rawHttpOverTls || network == "xhttp"_L1 || network == "xdrive"_L1) return true;
        const auto preference = dataManager->settingsRepo->xray_vless_preference;
        return preference == XrayVless::All || (traits.reality && preference == XrayVless::XhttpAndReality);
    }

    namespace {
        class VlessLinkFacts {
        public:
            explicit VlessLinkFacts(const QUrl &url) : query(url) {}

            [[nodiscard]] VlessTraits traits() const {
                VlessTraits found;
                found.transport = NormalizeXrayNetwork(word("type"));
                found.reality = security() == "reality"_L1;
                found.xrayOnly = needsXray(found);
                // Over TLS sing-box would speak HTTP/2 instead of this header.
                const bool isRaw = found.transport.isEmpty() || found.transport == "raw"_L1;
                found.rawHttpOverTls = isRaw && text("headerType") == "http"_L1 && isOnTls();
                return found;
            }

        private:
            [[nodiscard]] QString text(const char *key) const { return query.queryItemValue(QLatin1String(key), QUrl::FullyDecoded); }
            [[nodiscard]] QString word(const char *key) const { return text(key).trimmed(); }
            [[nodiscard]] QString security() const { return word("security").toLower(); }

            [[nodiscard]] bool needsXray(const VlessTraits &found) const {
                // Masks, other names for the certificate, and cipher suites that sing-box refuses.
                static const QStringList keys{u"fm"_s, u"finalmask"_s, u"vcn"_s, u"cs"_s};
                if (std::any_of(keys.begin(), keys.end(), [this](const QString &key) { return query.hasQueryItem(key); })) return true;
                const auto encryption = text("encryption");
                if (!encryption.isEmpty() && encryption != "none"_L1) return true;
                if (word("flow").toLower() == "xtls-rprx-vision-udp443"_L1 || !text("extra").isEmpty()) return true;
                // The ML-DSA-65 signature of REALITY.
                if (found.reality && !word("pqv").isEmpty()) return true;
                // A path of its own instead of a service name: sing-box escapes the slashes.
                return found.transport == "grpc"_L1 && text("serviceName").startsWith(u'/');
            }

            // The way TLS::readLink decides it: a name alone is enough.
            [[nodiscard]] bool isOnTls() const {
                static const QStringList yes{u"tls"_s, u"true"_s, u"1"_s, u"reality"_s}, no{u"none"_s, u"false"_s, u"0"_s};
                const auto said = security();
                if (yes.contains(said) || no.contains(said)) return yes.contains(said);
                return !word(query.hasQueryItem(u"peer"_s) ? "peer" : "sni").isEmpty();
            }

            const QUrlQuery query;
        };
    }

    bool useXrayVless(const QString &link) {
        const QUrl url(link);
        return url.isValid() && useXrayVless(VlessLinkFacts(url).traits());
    }

    namespace {
        // What becomes of a connection when sing-box does not apply a mask.
        enum class WithoutMask { Same, Works, Fails, Unknown };

        struct ForeignMask {
            const char *type;
            bool isForTcp;
            bool isForUdp;
            WithoutMask outcome;
        };

        // The masks that Xray has. "filter" looks at who connects, so a client never uses it.
        constexpr ForeignMask foreignMasks[] = {
            {"filter", true, true, WithoutMask::Same},
            {"fragment", true, false, WithoutMask::Works},
            {"noise", false, true, WithoutMask::Works},
            {"udphop", false, true, WithoutMask::Works},
            {"header-custom", true, true, WithoutMask::Fails},
            {"sudoku", true, true, WithoutMask::Fails},
            {"proxy-protocol", true, false, WithoutMask::Fails},
            {"xmc", true, false, WithoutMask::Fails},
            {"mkcp-legacy", false, true, WithoutMask::Fails},
            {"salamander", false, true, WithoutMask::Fails},
            {"xdns", false, true, WithoutMask::Fails},
            {"xicmp", false, true, WithoutMask::Fails},
            {"realm", false, true, WithoutMask::Fails},
        };

        WithoutMask outcomeWithout(const QString &type, bool isUdp) {
            const auto mask = std::find_if(std::begin(foreignMasks), std::end(foreignMasks), [&](const ForeignMask &one) {
                return type == QLatin1String(one.type) && (isUdp ? one.isForUdp : one.isForTcp);
            });
            return mask == std::end(foreignMasks) ? WithoutMask::Unknown : mask->outcome;
        }

        QJsonObject finalmaskOfLink(const QUrlQuery &query, const QString &key) {
            if (!query.hasQueryItem(key)) return {};
            QJsonParseError problem;
            QJsonDocument document;
            // Mostly keys and bytes in base64, so a '+' is more likely itself than a space.
            const auto readings = queryValueDecodings(query, key, false);
            for (const auto &reading : readings) {
                document = QJsonDocument::fromJson(reading.toUtf8(), &problem);
                if (problem.error == QJsonParseError::NoError) break;
            }
            if (problem.error != QJsonParseError::NoError) {
                ParseDiag::Warn(key, ValidationText::tr("The finalmask value is not valid JSON (%1), so it was ignored.").arg(problem.errorString()));
            } else if (!document.isObject()) {
                ParseDiag::Warn(key, ValidationText::tr("The finalmask value must be a JSON object, so it was ignored."));
            }
            auto finalmask = document.object();
            UpgradeXrayFinalmask(finalmask);
            return finalmask;
        }

        // False when the server needs this mask.
        bool reportForeignMask(const QJsonValue &mask, bool isUdp, const QString &field, const QStringList &handled) {
            const auto type = mask.toObject().value("type"_L1);
            if (!type.isString()) {
                ParseDiag::Warn(field, ValidationText::tr("This finalmask entry has no mask type, so it was ignored."));
                return true;
            }
            const auto name = type.toString();
            if (handled.contains(name)) return true;
            switch (outcomeWithout(name, isUdp)) {
                case WithoutMask::Same:
                    return true;
                case WithoutMask::Works:
                    ParseDiag::Warn(field, ValidationText::tr("sing-box does not run this Xray mask, so it was dropped; the server accepts the connection without it."), name);
                    return true;
                case WithoutMask::Fails:
                    ParseDiag::Error(field, ValidationText::tr("sing-box cannot run this Xray mask, and the server needs it. Import the server's Xray configuration instead."), name);
                    return false;
                case WithoutMask::Unknown:
                    break;
            }
            ParseDiag::Error(field, ValidationText::tr("Unknown Xray mask, which the server may need. Import the server's Xray configuration instead."), name);
            return false;
        }

        // Go finds a key in any spelling.
        bool hasQuicSettings(const QJsonObject &finalmask) {
            for (auto item = finalmask.begin(); item != finalmask.end(); ++item) {
                if (item.key().compare("quicParams"_L1, Qt::CaseInsensitive) == 0 && !item.value().isNull()) return true;
            }
            return false;
        }
    }

    bool ReportXrayOnlyLinkKeys(const QUrlQuery &query, XrayOnlyLinkLayer layer, const QStringList &handled, QJsonObject *parsed) {
        const auto key = query.hasQueryItem(u"fm"_s) ? u"fm"_s : u"finalmask"_s;
        const auto finalmask = finalmaskOfLink(query, key);
        if (parsed != nullptr) *parsed = finalmask;

        // Masks for the other kind of traffic would not do anything in Xray either.
        const bool isUdp = layer != XrayOnlyLinkLayer::Tcp;
        const auto place = key + (isUdp ? ".udp"_L1 : ".tcp"_L1);
        const auto masks = finalmask.value(isUdp ? "udp"_L1 : "tcp"_L1);
        if (!masks.isUndefined() && !masks.isNull() && !masks.isArray()) {
            ParseDiag::Warn(place, ValidationText::tr("This finalmask layer must be a list of masks, so it was ignored."));
        }
        bool isUsable = true;
        const auto list = masks.toArray();
        for (qsizetype i = 0; i < list.size(); ++i) {
            if (!reportForeignMask(list[i], isUdp, u"%1[%2]"_s.arg(place).arg(i), handled)) isUsable = false;
        }

        if (layer == XrayOnlyLinkLayer::Quic && !handled.contains(u"quicParams"_s) && hasQuicSettings(finalmask)) {
            ParseDiag::Warn(key + ".quicParams"_L1, ValidationText::tr("sing-box does not read Xray's QUIC settings, so they were dropped."));
        }
        const auto names = query.queryItemValue(u"vcn"_s, QUrl::FullyDecoded).trimmed();
        if (!names.isEmpty() && !handled.contains(u"vcn"_s)) {
            ParseDiag::Warn(u"vcn"_s, ValidationText::tr("sing-box cannot check the certificate against these names, so it checks it against the server name instead."), names);
        }
        return isUsable;
    }
}
