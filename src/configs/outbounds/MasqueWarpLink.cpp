// FenOsa · 2026-12-23 · GPL-3.0
#include <QHash>
#include <QRegularExpression>

#include <algorithm>

#include "include/base/Net.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/Warp.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/MasqueTunnel.h"
#include "include/configs/outbounds/masque.h"
#include "include/validation/ValidationText.h"

// The links to WARP that v2rayNG, MahsaNG and Hiddify write, each in its own way.
namespace Configs {
    using namespace Qt::StringLiterals;

    // Hiddify reads its keys in any case, with "_" and "-" or without, so they are met in many spellings. The first one counts.
    class WarpParameters {
    public:
        explicit WarpParameters(const QUrlQuery &query) {
            for (const auto &[key, value] : query.queryItems(QUrl::FullyDecoded)) {
                const auto name = key.toLower().remove(u'_').remove(u'-');
                if (!values.contains(name)) values.insert(name, value.trimmed());
            }
        }

        [[nodiscard]] QString of(const QString &key) const { return values.value(key); }

        // The first that is not empty.
        [[nodiscard]] QString firstOf(const QStringList &keys) const {
            for (const auto &key : keys) {
                if (const auto value = of(key); !value.isEmpty()) return value;
            }
            return {};
        }

        [[nodiscard]] bool isOn(const QString &key) const {
            return of(key) == "1"_L1 || of(key).compare("true"_L1, Qt::CaseInsensitive) == 0;
        }

    private:
        QHash<QString, QString> values;
    };

    namespace {
        // The server that new devices are sent to. It speaks HTTP/3 as well as HTTP/2.
        constexpr auto warpServer = "162.159.198.2"_L1;

        // The user is cut out: it is a key in base64, and with a "/" in it QUrl would look for the server at the wrong place.
        QPair<QString, QString> warpLoginAndLink(const QString &link) {
            static const QRegularExpression form(u"^([^:/?#]*://)(?:([^?#]*)@)?([^/?#]*)[^?#]*(.*)$"_s, QRegularExpression::DotMatchesEverythingOption);
            const auto found = form.match(link);
            return {PercentDecodeLenient(found.captured(2)).trimmed(), found.captured(1) + found.captured(3) + found.captured(4)};
        }

        // Keys come as PEM, in several lines, in the alphabet of URLs or without the "=" at the end.
        QString warpKey(QString text) {
            static const QRegularExpression extra(u"-----(BEGIN|END)[^-]*-----|\\s+"_s);
            text.remove(extra).replace(u'-', u'+').replace(u'_', u'/');
            while (text.endsWith(u'=')) text.chop(1);
            return text + QString((4 - text.size() % 4) % 4, u'=');
        }

        // 3x-ui writes links for servers of its own that look the same but have the sign-in there.
        bool isForSignIn(const QUrlQuery &query) {
            const auto names = MasqueLinkHeaders(query).value_or(QJsonObject()).keys();
            return std::ranges::any_of(names, &IsAuthorizationHeader);
        }

        // Cloudflare lets only its own request in.
        void reportWarpRequest(const WarpParameters &parameters) {
            QStringList ignored;
            const auto path = parameters.of(u"path"_s), host = parameters.of(u"host"_s);
            if (!parameters.of(u"headers"_s).isEmpty()) ignored << u"headers"_s;
            if (!path.isEmpty() && path != "/"_L1) ignored << u"path"_s;
            if (!host.isEmpty() && host.compare("cloudflareaccess.com"_L1, Qt::CaseInsensitive) != 0) ignored << u"host"_s;
            if (ignored.isEmpty()) return;
            ParseDiag::Warn(ignored.join(", "_L1),
                            ValidationText::tr("Ignored; FenOsa opens a WARP tunnel with Cloudflare's own request, without custom headers, host or path."));
        }
    }

    bool masque::readLink(const Wire::LinkIn &from) {
        const auto [login, text] = warpLoginAndLink(from.raw());
        const Wire::LinkIn link(text);
        if (text.isEmpty() || !link.isValid()) return false;
        const WarpParameters parameters(link.query());
        Server::readLink(link);
        if (!readLinkKeys(link, parameters, login)) return false;
        readLinkEndpoint(parameters);
        readLinkTunnel(parameters);
        readLinkTls(link, parameters);
        reportWarpRequest(parameters);
        const bool isPossible = ReportXrayOnlyLinkKeys(link.query(), http_version == 2 ? XrayOnlyLinkLayer::Tcp : XrayOnlyLinkLayer::Quic);
        return isPossible && !private_key.isEmpty() && !server.isEmpty();
    }

    // Hiddify has the name of the device where the others have the key.
    bool masque::readLinkKeys(const Wire::LinkIn &link, const WarpParameters &parameters, const QString &login) {
        auto key = parameters.firstOf({u"privatekey"_s, u"key"_s});
        if (key.isEmpty()) key = login;
        private_key = warpKey(key);
        peer_public_key = warpKey(parameters.firstOf({u"publickey"_s, u"peer"_s, u"peerpublickey"_s, u"endpointpublickey"_s}));
        if (!key.isEmpty()) return true;
        if (isForSignIn(link.query())) {
            ParseDiag::Error(u"headers"_s,
                             ValidationText::tr("This link is for a MASQUE server that signs in with an Authorization header. Add it as a MASQUE IP profile with the header under Extra Headers."));
        } else {
            ParseDiag::Error(u"private_key"_s, ValidationText::tr("The link has no WARP device key, so it cannot be used."));
        }
        return false;
    }

    void masque::readLinkEndpoint(const WarpParameters &parameters) {
        if (const auto endpoint = parameters.firstOf({u"endpoint"_s, u"endpoint6"_s}); !endpoint.isEmpty()) {
            SplitWarpEndpoint(endpoint, 443, server, server_port);
            server = toAceHost(server);
        } else if (!IsIpAddress(server) && !server.contains(u'.')) {
            // No server, but a name that Hiddify gave the device.
            server = warpServer;
            server_port = 443;
        }
        if (server_port == 0) server_port = 443;
    }

    void masque::readLinkTunnel(const WarpParameters &parameters) {
        QStringList items;
        for (const auto &key : {u"address"_s, u"addr"_s, u"ip"_s, u"ipv4"_s, u"localaddress"_s, u"addr6"_s, u"ipv6addr"_s}) items << parameters.of(key).split(u',');
        address = MasqueAddresses(items);
        address.removeDuplicates();
        if (address.isEmpty()) address << warpDeviceAddress;

        const auto size = parameters.of(u"mtu"_s);
        if (!size.isEmpty() && AcceptOptional(u"mtu"_s, Validation::Int(size, 0, 65535), size)) mtu = size.toInt();

        auto versions = parameters.firstOf({u"transport"_s, u"vhttp"_s, u"alpn"_s}).toLower();
        if (versions.isEmpty() && parameters.isOn(u"h2"_s)) versions = u"h2"_s;
        static const QRegularExpression separator(u"[,\\s]+"_s);
        const auto list = versions.split(separator);
        const bool hasSecond = list.contains("h2"_L1), hasThird = list.contains("h3"_L1);
        if (hasSecond != hasThird) useOnlyHttp(hasSecond ? 2 : 3);

        auto interval = parameters.firstOf({u"keepalive"_s, u"keepaliveperiod"_s, u"udpkeepaliveperiod"_s});
        // MahsaNG leaves the unit out.
        if (Validation::ToInt(interval)) interval += u's';
        if (!interval.isEmpty() && AcceptOptional(u"keepalive"_s, Validation::Duration(interval), interval)) quic.keep_alive_period = interval;

        // Packets of noise before the handshake of QUIC: the core has a way of its own for that.
        const auto noise = parameters.of(u"wnoise"_s).toLower();
        if (http_version != 2 && !noise.isEmpty() && noise != "none"_L1) dial.quic_opener = true;
    }

    void masque::readLinkTls(const Wire::LinkIn &link, const WarpParameters &parameters) {
        const auto usualName = tls.server_name;
        tls.readLink(link);
        tls.enabled = true;
        // What TLS takes from "peer" and "alpn" means something else here.
        const auto sni = parameters.firstOf({u"sni"_s, u"masquesni"_s, u"servername"_s});
        tls.server_name = sni.isEmpty() ? usualName : sni;
        tls.alpn.clear();
        if (!parameters.of(u"masqueinsecure"_s).isEmpty()) tls.insecure = parameters.isOn(u"masqueinsecure"_s);
        // The core refuses a second pin beside the key of the server.
        const auto pins = parameters.firstOf({u"pin"_s, u"pinnedpeerpublickeysha256"_s, u"certificatepublickeysha256"_s});
        if (!pins.isEmpty() && peer_public_key.isEmpty()) tls.certificate_public_key_sha256 = CertificatePinsFromHex(pins.split(u',', Qt::SkipEmptyParts));
    }
} // namespace Configs
