// FenOsa · 2026-12-23 · GPL-3.0
#include <QJsonDocument>
#include <QMap>
#include <QRegularExpression>

#include "include/base/Net.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/WireguardNoise.h"
#include "include/configs/outbounds/wireguard.h"
#include "include/validation/ValidationText.h"

// Links that begin with wg, wireguard, awg, amneziawg or warp. There is no common form, so many spellings are read.
namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // Settings of AmneziaWG by their usual names, each with the name that the link has for it.
        struct LinkSetting {
            QString key;
            QString text;
        };
        using LinkSettings = QMap<QString, LinkSetting>;

        // Karing: a JSON object.
        void readObfuscation(const QJsonObject &from, const QString &key, LinkSettings &into) {
            for (auto item = from.begin(); item != from.end(); ++item) {
                const auto name = AmneziaWg::amneziaName(item.key());
                const auto value = item.value();
                if (name.isEmpty()) ParseDiag::Warn(key + u'.' + item.key(), ValidationText::tr("Unknown setting, ignored."));
                else into.insert(name, {name, value.isBool() ? QVariant(value.toBool()).toString() : RangeFromJson(value)});
            }
        }

        // Shadowrocket: up to nine numbers, of which a 0 stands for a setting that is not there.
        bool readObfuscation(const QString &list, LinkSettings &into) {
            static const QRegularExpression numbers(uR"(^\d+(,\d+){0,8}$)"_s), zero(u"^0+$"_s);
            static const QStringList names{u"jc"_s, u"jmin"_s, u"jmax"_s, u"s1"_s, u"s2"_s, u"h1"_s, u"h2"_s, u"h3"_s, u"h4"_s};
            if (!numbers.match(list).hasMatch()) return list.isEmpty();
            const auto items = list.split(u',');
            for (qsizetype i = 0; i < items.size(); ++i) {
                if (!zero.match(items[i]).hasMatch()) into.insert(names[i], {names[i], items[i]});
            }
            return true;
        }

        // obfs=amneziawg&obfsParam=…, in any letter case. False if the settings are there and cannot be read: the server would not answer without them.
        bool readObfuscation(const Wire::LinkIn &link, LinkSettings &into) {
            QString kind, key;
            for (const auto &[name, value] : link.query().queryItems(QUrl::FullyDecoded)) {
                const auto plain = name.toLower();
                if (plain == "obfs"_L1) kind = value.trimmed();
                if (plain == "obfsparam"_L1 && key.isEmpty()) key = name;
            }
            static const QStringList known{QString(), u"amneziawg"_s, u"none"_s};
            if (!known.contains(kind.toLower())) {
                ParseDiag::Warn(u"obfs"_s, ValidationText::tr("Unknown obfuscation, ignored; the server may not accept the connection without it."), kind);
            }
            if (key.isEmpty()) return true;
            for (const auto &text : queryValueDecodings(link.query(), key, false)) {
                const auto document = QJsonDocument::fromJson(text.toUtf8());
                if (!document.isObject()) continue;
                readObfuscation(document.object(), key, into);
                return true;
            }
            if (readObfuscation(link.text(key).remove(u' '), into)) return true;
            ParseDiag::Error(key, ValidationText::tr("Not a JSON object, so the AmneziaWG settings in it cannot be read."));
            return false;
        }

        // The other end is Cloudflare's, the same for every account.
        void completeWarp(wireguard &server) {
            const auto host = u"engage.cloudflareclient.com"_s;
            constexpr int port = 2408;
            if (server.peer.public_key.isEmpty()) server.peer.public_key = u"bmXOC+F1FxEMF9dyiK2H5/1SUtzH0JuVo51h2wPfgyo="_s;
            if (server.address.isEmpty()) server.address << u"172.16.0.2/32"_s;
            if (IsIpAddress(server.server) || server.server.contains(u'.')) return;
            // Hiddify looks for an endpoint that works when it finds one of these words in place of a host.
            static const QStringList searches{u"auto"_s, u"auto4"_s, u"auto6"_s, u"random"_s};
            if (searches.contains(server.server.toLower())) {
                ParseDiag::Warn(u"server"_s, ValidationText::tr("The link lets the app pick a WARP endpoint; FenOsa uses %1:%2.")
                                                 .arg(host).arg(port), server.server);
            }
            server.setAddress(host);
            server.setPort(port);
        }
    }

    bool wireguard::readLink(const Wire::LinkIn &from) {
        LinkSettings settings;
        if (!from.isValid() || !readObfuscation(from, settings)) return false;
        const bool isUsable = ReportXrayOnlyLinkKeys(from.query(), XrayOnlyLinkLayer::Udp);
        Server::readLink(from);

        const bool isWarp = from.scheme() == "warp"_L1;
        if (from.url().port() < 0) server_port = isWarp ? 2408 : 51820;
        // Of Cloudflare's tunnels.
        if (isWarp) mtu = 1280;
        Wireguard::Settings().read(*this, from);
        Wireguard::PeerSettings().read(peer, from);
        if (from.has(u"reserved"_s)) peer.reserved = Wireguard::ReadReserved(from.text(u"reserved"_s), u"reserved"_s);
        // In a link for WARP it is the number of a device or a licence.
        if (private_key.isEmpty() && !isWarp) private_key = from.url().userName().trimmed();
        if (isWarp && private_key.isEmpty()) {
            ParseDiag::Error(u"private_key"_s, ValidationText::tr("This link has no WARP key: the app it was made for registers a WARP device itself."));
            return false;
        }
        if (isWarp) completeWarp(*this);
        tidyAddresses();

        QStringList allowed;
        for (const auto &[key, value] : from.query().queryItems(QUrl::FullyDecoded)) {
            // What the link says itself counts more than what is packed in obfsParam.
            if (const auto name = amneziaName(key); !name.isEmpty()) settings.insert(name, {key, value});
            if (key.toLower().remove(u'_') == "allowedips"_L1) allowed << Wireguard::SplitAddresses(value);
        }
        Wireguard::WarnOfSplitTunnel(u"allowed_ips"_s, allowed);
        enable_amnezia = from.isOn(u"enable_amnezia"_s);
        for (auto setting = settings.cbegin(); setting != settings.cend(); ++setting) takeAmnezia(setting.key(), setting->text, setting->key);

        const bool hasJunk = settings.contains(u"jc"_s) || settings.contains(u"jmin"_s) || settings.contains(u"jmax"_s);
        const XrayNoise noise{from.text(u"wnoise"_s).trimmed(), from.text(u"wnoisecount"_s), from.text(u"wpayloadsize"_s)};
        if (noise.applyTo(*this, hasJunk)) dial.quic_opener = true;
        if (from.has(u"ifp"_s) || from.has(u"ifpm"_s) || from.has(u"ifpp"_s)) {
            HiddifyNoise{from.text(u"ifpm"_s), from.text(u"ifp"_s), from.text(u"ifps"_s), from.text(u"ifpp"_s).split(u',', Qt::SkipEmptyParts), u"ifpm"_s, u"ifpp"_s}.applyTo(*this);
        }
        replaceCounterTags({});
        return isUsable && isComplete();
    }
} // namespace Configs
