// FenOsa · 2026-12-23 · GPL-3.0
#include <QRegularExpression>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/HysteriaRules.h"
#include "include/configs/outbounds/HysteriaSettings.h"
#include "include/configs/outbounds/HysteriaSpeed.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        struct HysteriaLinkText {
            QString link;
            QStringList ports;
        };

        // "host:1000,2000-3000" is nothing that QUrl can read, so the list is cut out and the first port stays.
        HysteriaLinkText withoutPortList(const QString &link) {
            // The "?+" keeps to a user it has found: a password may look like a list too.
            static const QRegularExpression address(u"^([^:]*://(?:[^/?#]*@)?+(?:\\[[^\\]/?#]*\\]|(?!\\[)[^/?#@]*)):([^/?#@]*)"_s);
            static const QRegularExpression separator(u"[,-]"_s);
            const auto found = address.match(link);
            const auto list = found.captured(2);
            const auto end = list.indexOf(separator);
            if (end < 0) return {link, {}};
            // QUrl would make some other port of one that is too large.
            const auto first = list.first(end).trimmed();
            const auto port = Validation::Port(first).isEmpty() ? u':' + first : QString();
            return {found.captured(1) + port + link.sliced(found.capturedEnd(2)), HysteriaPorts(list.split(u','))};
        }

        // Hexadecimal with or without separators, or base64. The core wants the latter.
        std::optional<QString> hysteriaPin(const QString &pin) {
            using Validation::Base64Key;
            const auto digits = QString(pin).remove(u':').remove(u'-');
            const bool isHex = Validation::Hex(digits, 64, 64, true, Validation::Empty::Required).isEmpty();
            if (!isHex && !Base64Key(pin, 32).isEmpty() && !Base64Key(pin, 32, false, false).isEmpty()) return {};
            const auto hash = isHex ? QByteArray::fromHex(digits.toLatin1()) : QByteArray::fromBase64(pin.toLatin1());
            return QString::fromLatin1(hash.toBase64());
        }

        void readHysteriaPins(const Wire::LinkIn &link, QStringList &into) {
            const auto key = u"pinSHA256"_s;
            for (const auto &item : link.text(key).split(u',', Qt::SkipEmptyParts)) {
                const auto pin = item.trimmed();
                const auto hash = hysteriaPin(pin);
                if (!hash) ParseDiag::Error(key, ValidationText::tr("The certificate pin must be a SHA-256 hash in hex (64 characters) or base64 (44 characters)."), pin);
                else if (!into.contains(*hash)) into << *hash;
            }
        }

        QString hysteriaUser(const QUrl &url) {
            const auto password = url.password();
            return password.isEmpty() ? url.userName() : url.userName() + u':' + password;
        }
    }

    // The realm link has the address of the meeting place where others have the server's.
    bool hysteria::readLink(const Wire::LinkIn &from) {
        static const QRegularExpression realmScheme(u"^(?:hysteria2|hy2)\\+realm(\\+http)?://"_s);
        const auto realm = realmScheme.match(from.raw());
        const auto [text, ports] = realm.hasMatch() ? HysteriaLinkText{u"hysteria2://"_s + from.raw().sliced(realm.capturedLength()), {}} : withoutPortList(from.raw());
        const Wire::LinkIn link(text);
        if (!link.isValid()) {
            if (link.isReadable()) ParseDiag::Error(u"server_port"_s, ValidationText::tr("Must be a port number from 1 to 65535."));
            return false;
        }
        Server::readLink(link);
        server_ports = ports;
        protocol_version = link.scheme() == "hysteria"_L1 ? u"1"_s : u"2"_s;
        realm_enabled = realm.hasMatch();

        HysteriaSettings(isFirst()).read(*this, link);
        // Panels write these with a unit, although they are plain numbers by the book.
        if (const auto key = u"upmbps"_s; link.has(key)) up_mbps = MbpsFromText(link.text(key), key);
        if (const auto key = u"downmbps"_s; link.has(key)) down_mbps = MbpsFromText(link.text(key), key);
        // Other clients keep the list of ports here.
        for (const auto &key : {u"mport"_s, u"mports"_s}) {
            const auto listed = HysteriaPorts(link.text(key).split(u','));
            if (!RealmActive() && !listed.isEmpty()) server_ports = listed;
        }
        tls.readLink(link);
        tls.enabled = true;
        readHysteriaPins(link, tls.certificate_sha256);
        quic.readLink(link);

        if (isFirst()) readFirstLink(link);
        else readSecondLink(link);
        if (RealmActive()) readRealmLink(link, realm.hasCaptured(1));
        else if (server_port == 0 && server_ports.isEmpty()) server_port = 443;
        dropBadPacketSizes();
        dropBadHops(link.text(u"hop_interval"_s).trimmed(), link.text(u"hop_interval_max"_s).trimmed(), u"hop_interval"_s);
        return true;
    }

    void hysteria::readFirstLink(const Wire::LinkIn &from) {
        RefuseHysteriaTransport(from.text(u"protocol"_s), u"protocol"_s);
        for (const auto &form : HysteriaAuthForms()) {
            if (!from.has(form.inLinks)) continue;
            auth = from.text(form.inLinks);
            auth_type = form.type;
        }
        TakeFirstQuic(quic, from.text(u"recv_window_conn"_s), from.text(u"recv_window"_s), from.isOn(u"disable_mtu_discovery"_s));
        ReportXrayOnlyLinkKeys(from.query(), XrayOnlyLinkLayer::Quic);
    }

    void hysteria::readSecondLink(const Wire::LinkIn &from) {
        password = hysteriaUser(from.url());
        HysteriaDisguise().read(*this, from);
        if (!from.has(u"obfs"_s)) {
            const auto isGiven = [&from](const QString &key) { return from.has(key); };
            const QStringList sizes{u"min_packet_size"_s, u"minPacketSize"_s, u"max_packet_size"_s, u"maxPacketSize"_s};
            obfs_type = std::any_of(sizes.begin(), sizes.end(), isGiven) ? u"gecko"_s : u"salamander"_s;
        }
        if (RealmActive()) {
            ReportXrayOnlyLinkKeys(from.query(), XrayOnlyLinkLayer::Quic);
            return;
        }
        QJsonObject finalmask;
        ReportXrayOnlyLinkKeys(from.query(), XrayOnlyLinkLayer::Quic, {u"salamander"_s, u"udphop"_s, u"quicParams"_s}, &finalmask);
        ReadHysteriaFinalmask(*this, finalmask, from.has(u"fm"_s) ? u"fm"_s : u"finalmask"_s);
    }

    void hysteria::readRealmLink(const Wire::LinkIn &from, bool isPlainHttp) {
        auto place = from.url().adjusted(QUrl::RemoveUserInfo | QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment);
        place.setScheme(isPlainHttp ? u"http"_s : u"https"_s);
        realm_server_url = place.toString(QUrl::FullyEncoded);
        // What stands before the "@" is for the meeting place here.
        realm_token = hysteriaUser(from.url());
        password = from.text(u"auth"_s);
        if (password.isEmpty()) ParseDiag::Error(u"auth"_s, ValidationText::tr("A realm link carries the Hysteria password in its auth parameter, and it is missing."));
        if (realm_token.isEmpty()) ParseDiag::Error(u"token"_s, ValidationText::tr("The realm token before '@' is missing."));

        const auto path = from.url().path(QUrl::FullyEncoded);
        realm_id = QUrl::fromPercentEncoding(path.sliced(path.startsWith(u'/') ? 1 : 0).toUtf8());
        if (realm_id.contains(u'/')) ParseDiag::Error(u"realm_id"_s, ValidationText::tr("The realm name must be a single path segment."), realm_id);

        for (const auto &server : from.query().allQueryItemValues(u"stun"_s, QUrl::FullyDecoded)) {
            if (const auto address = server.trimmed(); !address.isEmpty()) realm_stun_servers << address;
        }
        // Those of Hysteria's own client.
        if (realm_stun_servers.isEmpty()) realm_stun_servers = {u"stun.nextcloud.com:3478"_s, u"stun.sip.us:3478"_s, u"global.stun.twilio.com:3478"_s};
        if (const auto port = from.text(u"lport"_s).trimmed(); !port.isEmpty()) {
            ParseDiag::Warn(u"lport"_s, ValidationText::tr("sing-box cannot pick the local UDP port, so the system chooses one."), port);
        }
        server.clear();
        server_port = 0;
    }
} // namespace Configs
