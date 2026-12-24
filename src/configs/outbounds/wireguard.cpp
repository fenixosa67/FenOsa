// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/wireguard.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

#include "include/base/Json.h"
#include "include/base/Text.h"
#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/WireguardNoise.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        const auto wireguardKeepalive = u"persistent_keepalive_interval"_s;

        QString wireguardSeconds(const QString &text) {
            return Validation::IntOrRange(text, 0, INT_MAX);
        }

        // Three numbers, whatever stands between and around them; nothing if they are not.
        QList<int> reservedNumbers(const QString &text) {
            static const QRegularExpression frame(uR"(^\s*\[|\]\s*$)"_s), separators(uR"([\s,;-]+)"_s);
            QList<int> bytes;
            for (const auto &item : QString(text).remove(frame).split(separators, Qt::SkipEmptyParts)) {
                const auto number = Validation::ToInt(item).value_or(-1);
                if (number < 0 || number > 255) return {};
                bytes << static_cast<int>(number);
            }
            return bytes.size() == 3 ? bytes : QList<int>();
        }

        QList<int> reservedBytes(const QString &text) {
            QList<int> bytes;
            if (!Validation::Base64Key(text, 3).isEmpty()) return bytes;
            for (const auto byte : QByteArray::fromBase64(text.toLatin1())) bytes << static_cast<uchar>(byte);
            return bytes;
        }

        QString reservedText(const QList<int> &bytes) {
            return QListInt2QListString(bytes).join(u',');
        }

        QString reservedProblem(const QString &text) {
            const bool isGood = QStringView(text).trimmed().isEmpty() || !reservedNumbers(text).isEmpty();
            return isGood ? QString() : ValidationText::tr("Use three numbers from 0 to 255, for example 12,34,56.");
        }

        // The core has the bytes as a list of numbers or, like every list of bytes in Go, in Base64.
        QList<int> reservedFromJson(const QJsonValue &value) {
            const auto text = value.toString();
            const auto bytes = value.isString() ? reservedBytes(text) : QJsonArray2QListInt(value.toArray());
            // A saved profile keeps what it has.
            if (!ParseDiag::Active()) return bytes;
            return Wireguard::ReadReserved(bytes.isEmpty() ? text : reservedText(bytes), u"reserved"_s);
        }

        // Gives the names of today to what is there only under another one.
        QJsonObject withUsualNames(QJsonObject object, std::initializer_list<std::pair<QLatin1String, QLatin1String>> names) {
            for (const auto &[other, usual] : names) {
                if (object.contains(other) && !object.contains(usual)) object.insert(usual, object.value(other));
            }
            return object;
        }

        // sing-box before 1.11 had the settings of its only peer among the others, where "address" is this side's.
        QJsonObject wireguardPeerIn(const QJsonObject &object, const QJsonArray &peers) {
            auto peer = peers.isEmpty() ? object : peers.first().toObject();
            if (peers.isEmpty()) peer.remove("address"_L1);
            return withUsualNames(peer, {{"server"_L1, "address"_L1}, {"server_port"_L1, "port"_L1},
                                         {"peer_public_key"_L1, "public_key"_L1}, {"preshared_key"_L1, "pre_shared_key"_L1}});
        }

        void warnOfMorePeers(qsizetype count) {
            if (count > 1) ParseDiag::Warn(u"peers"_s, ValidationText::tr("Only the first of the %1 peers is used.").arg(count));
        }

        // "Everything" is also written as two halves, or as all but the local networks.
        bool isFullTunnel(const QStringList &allowed) {
            double ipv4 = 0, ipv6 = 0;
            for (const auto &item : allowed) {
                const auto [network, length] = QHostAddress::parseSubnet(item);
                if (length >= 0) (network.protocol() == QAbstractSocket::IPv4Protocol ? ipv4 : ipv6) += std::ldexp(1.0, -length);
            }
            return std::max(ipv4, ipv6) >= 0.5;
        }

        // Every setting of AmneziaWG that mihomo has as text.
        std::vector<std::pair<const char *, const std::string *>> amneziaTexts(const clash::Amnezia &from) {
            return {{"jc", &from.jc}, {"jmin", &from.jmin}, {"jmax", &from.jmax}, {"s1", &from.s1}, {"s2", &from.s2}, {"s3", &from.s3}, {"s4", &from.s4},
                    {"h1", &from.h1}, {"h2", &from.h2}, {"h3", &from.h3}, {"h4", &from.h4},
                    {"i1", &from.i1}, {"i2", &from.i2}, {"i3", &from.i3}, {"i4", &from.i4}, {"i5", &from.i5},
                    {"header_protection_key", &from.header_protection_key}, {"content_padding_addition", &from.content_padding_addition},
                    {"rekey_after_time", &from.rekey_after_time}, {"rekey_timeout", &from.rekey_timeout}, {"reject_after_time", &from.reject_after_time},
                    {"keepalive_timeout", &from.keepalive_timeout}, {"max_handshake_attempts", &from.max_handshake_attempts}};
        }
    }

    namespace Wireguard {
        // The first name of a list of spellings counts least, the last one is the core's.
        const Wire::Table<wireguard> &Settings() {
            using Wire::Setting;
            static const Wire::Table<wireguard> table{
                Setting("private_key", &wireguard::private_key).readAs({u"pk"_s, u"privateKey"_s, u"privatekey"_s, u"private_key"_s})
                    .trimmed().must(Validation::Rules::Base64Key(32)).secret(),
                Setting("address", &wireguard::address).inLinks("local_address").readAs({u"localaddress"_s, u"ip"_s, u"address"_s, u"local_address"_s})
                    .listed([](const QString &text, const QString &key) {
                        return SplitAddresses(key == "local_address"_L1 ? QString(text).replace(u'-', u',') : text);
                    }, [](const QStringList &addresses) { return addresses.join(u'-'); }),
                Setting("mtu", &wireguard::mtu),
                Setting("system", &wireguard::system).inLinks("use_system_interface"),
                Setting("worker_count", &wireguard::worker_count).inLinks("workers"),
                Setting("udp_timeout", &wireguard::udp_timeout).trimmed().may(Validation::Rules::Duration()),
            };
            return table;
        }

        const Wire::Table<WireguardPeer> &PeerSettings() {
            using Wire::Setting;
            static const Wire::Table<WireguardPeer> table{
                Setting("public_key", &WireguardPeer::public_key)
                    .readAs({u"peerpub"_s, u"pub"_s, u"peerpublickey"_s, u"peerpk"_s, u"peer_pk"_s, u"peer_public_key"_s, u"publicKey"_s, u"publickey"_s, u"public_key"_s})
                    .trimmed().must(Validation::Rules::Base64Key(32)).secret(),
                Setting("pre_shared_key", &WireguardPeer::pre_shared_key)
                    .readAs({u"psk"_s, u"presharedKey"_s, u"presharedkey"_s, u"preshared_key"_s, u"pre_shared_key"_s})
                    .trimmed().must(Validation::Rules::Base64Key(32, false, true, Validation::Empty::Allowed)).secret(),
                Setting("persistent_keepalive_interval", &WireguardPeer::persistent_keepalive).readAs({u"keepalive"_s, u"persistent_keepalive"_s, wireguardKeepalive})
                    .taken(&RangeFromJson).trimmed().may(&wireguardSeconds),
            };
            return table;
        }

        QList<int> ReadReserved(const QString &text, const QString &shown) {
            const auto bytes = reservedNumbers(text);
            const auto problem = reservedProblem(text);
            if (problem.isEmpty()) return bytes;
            // Four digits are Base64 as well, but nobody means them so.
            const bool isList = std::ranges::all_of(text, [](QChar sign) { return sign.isDigit() || sign.isSpace() || QStringView(u",;-[]").contains(sign); });
            const auto decoded = isList ? QList<int>() : reservedBytes(text);
            if (decoded.isEmpty()) AcceptOptional(shown, problem, text);
            return decoded;
        }

        QStringList SplitAddresses(const QString &text) {
            return QString(text).remove(u' ').split(u',', Qt::SkipEmptyParts);
        }

        void WarnOfSplitTunnel(const QString &field, const QStringList &allowed) {
            if (allowed.isEmpty() || isFullTunnel(allowed)) return;
            ParseDiag::Warn(field, ValidationText::tr("Ignored; FenOsa sends all traffic of this profile through the tunnel."), allowed.join(", "_L1));
        }
    }

    bool wireguard::readSaved(const QJsonObject &object) {
        // The second is Hiddify's name for the kind with AmneziaWG.
        static const QStringList types{u"wireguard"_s, u"awg"_s};
        if (!types.contains(object.value("type"_L1).toString()) || !Server::readSaved(object)) return false;
        // What the core and mihomo take when it is left out; a new server starts with more.
        mtu = 1408;
        Wireguard::Settings().read(*this, withUsualNames(object, {{"local_address"_L1, "address"_L1}, {"workers"_L1, "worker_count"_L1}}));
        tidyAddresses();

        const auto peers = object.value("peers"_L1).toArray();
        const auto first = wireguardPeerIn(object, peers);
        server = toAceHost(first.value("address"_L1).toString());
        server_port = first.value("port"_L1).toInt();
        Wireguard::PeerSettings().read(peer, first);
        peer.reserved = reservedFromJson(first.value("reserved"_L1));
        const auto allowed = u"peers[0].allowed_ips"_s;
        Wireguard::WarnOfSplitTunnel(allowed, JsonStringList(first.value("allowed_ips"_L1), allowed));
        warnOfMorePeers(peers.size());

        // Ours, Hiddify's and the one of sing-box-extended. Another fork has the settings of AmneziaWG beside the rest.
        static const QStringList blocks{u"amnezia_wg"_s, u"awg"_s, u"amnezia"_s};
        const auto block = std::ranges::find_if(blocks, [&object](const QString &name) { return object.value(name).isObject(); });
        const auto amnezia = block == blocks.end() ? object : object.value(*block).toObject();
        const auto prefix = block == blocks.end() ? QString() : *block + u'.';
        readAmnezia(amnezia);
        if (const auto domain = amnezia.value("ip"_L1).toString().trimmed(); !domain.isEmpty()) {
            ParseDiag::Warn(prefix + "ip"_L1, ValidationText::tr("FenOsa cannot build this masquerade packet, so none is sent; the server does not need it."), domain);
        }
        const auto noise = object.value("noise"_L1).toObject().value("fake_packet"_L1).toObject();
        if (noise.value("enabled"_L1).toBool()) {
            const auto modeField = u"noise.fake_packet.mode"_s, packetsField = u"noise.fake_packet.packets"_s;
            HiddifyNoise{noise.value("mode"_L1).toString(), RangeFromJson(noise.value("count"_L1)), RangeFromJson(noise.value("size"_L1)),
                         JsonStringList(noise.value("packets"_L1), packetsField), modeField, packetsField}.applyTo(*this);
        }
        replaceCounterTags(prefix);
        return true;
    }

    bool wireguard::readClash(const clash::Entry &entry) {
        if (entry.type != "wireguard" || !Server::readClash(entry)) return false;
        const auto text = [](const std::string &value) { return QString::fromStdString(value).trimmed(); };
        const auto takePeer = [&](const auto &from) {
            server = toAceHost(QString::fromStdString(from.server));
            server_port = from.port;
            peer.public_key = text(from.public_key);
            peer.pre_shared_key = text(from.pre_shared_key);
        };
        // Beside a list of peers, mihomo looks at none of these settings but the reserved bytes.
        const bool hasPeers = !entry.peers.empty();
        auto reserved = entry.reserved.value_or(clash::Reserved());
        takePeer(entry);
        if (hasPeers) {
            const auto &first = entry.peers.front();
            takePeer(first);
            if (first.reserved && !(first.reserved->value.empty() && first.reserved->text.empty())) reserved = *first.reserved;
            QStringList allowed;
            for (const auto &item : first.allowed_ips) allowed << Wireguard::SplitAddresses(QString::fromStdString(item));
            Wireguard::WarnOfSplitTunnel(u"peers[0].allowed-ips"_s, allowed);
            warnOfMorePeers(static_cast<qsizetype>(entry.peers.size()));
        }
        const QList<int> numbers(reserved.value.begin(), reserved.value.end());
        peer.reserved = Wireguard::ReadReserved(numbers.isEmpty() ? QString::fromStdString(reserved.text) : reservedText(numbers), u"reserved"_s);

        private_key = text(entry.private_key);
        const bool isLongName = !entry.persistent_keepalive.empty();
        Wireguard::PeerSettings().take(peer, wireguardKeepalive, text(isLongName ? entry.persistent_keepalive : entry.keepalive),
                                       isLongName ? u"persistent-keepalive"_s : u"keepalive"_s);
        for (const auto &own : {entry.ip, entry.ipv6}) address << Wireguard::SplitAddresses(QString::fromStdString(own));
        tidyAddresses();
        mtu = entry.mtu > 0 ? entry.mtu.get() : 1408;
        if (entry.workers > 0) worker_count = entry.workers;

        const auto prefix = u"amnezia-wg-option."_s;
        const auto amnezia = entry.amnezia_wg_option.value_or(clash::Amnezia());
        enable_amnezia = entry.amnezia_wg_option.has_value();
        for (const auto &[key, value] : amneziaTexts(amnezia)) {
            if (!value->empty()) takeAmnezia(QString::fromLatin1(key), QString::fromStdString(*value), prefix + QLatin1String(key));
        }
        random_trailers = amnezia.random_trailers;
        disable_cookies = amnezia.disable_cookies;
        const XrayNoise noise{text(entry.wnoise), QString::fromStdString(entry.wnoisecount), QString::fromStdString(entry.wpayloadsize)};
        const bool hasJunk = !(amnezia.jc.empty() && amnezia.jmin.empty() && amnezia.jmax.empty());
        if (noise.applyTo(*this, hasJunk)) dial.quic_opener = true;
        replaceCounterTags(prefix);

        const auto place = hasPeers ? u"peers[0]."_s : QString();
        if (private_key.isEmpty()) ParseDiag::Error(u"private-key"_s, Validation::Required(private_key));
        if (peer.public_key.isEmpty()) ParseDiag::Error(place + "public-key"_L1, Validation::Required(peer.public_key));
        if (server.isEmpty()) ParseDiag::Error(place + "server"_L1, ValidationText::tr("The server address is missing."));
        return isComplete();
    }

    void wireguard::tidyAddresses() {
        QStringList tidied;
        for (const auto &item : std::as_const(address)) {
            auto own = item.trimmed();
            if (own.isEmpty()) continue;
            if (!own.contains(u'/')) own += own.contains(u':') ? "/128"_L1 : "/32"_L1;
            if (!ParseDiag::Active() || AcceptOptional(u"address"_s, Validation::Cidr(own), own)) tidied << own;
        }
        address = tidied;
    }

    QString wireguard::link() const {
        Wire::LinkOut out(u"wg"_s, *this);
        Wireguard::Settings().write(*this, out.query());
        writeAmnezia(out.query());
        Wireguard::PeerSettings().write(peer, out.query());
        out.add(u"reserved"_s, QListInt2QListString(peer.reserved).join(u'-'));
        return out.text();
    }

    void wireguard::writePeer(QJsonObject &into, bool isForCore) const {
        QJsonObject object;
        Wireguard::PeerSettings().write(peer, object);
        // A number, unless it is a range. The core does not start with anything else.
        static const QRegularExpression range(uR"(^\d+-\d+$)"_s);
        if (!range.match(peer.persistent_keepalive).hasMatch()) object.remove(wireguardKeepalive);
        if (const int seconds = peer.persistent_keepalive.toInt(); seconds > 0) object.insert(wireguardKeepalive, seconds);
        if (!peer.reserved.isEmpty()) object.insert("reserved"_L1, QListInt2QJsonArray(peer.reserved));
        for (const auto &[from, to] : {std::pair("server"_L1, "address"_L1), std::pair("server_port"_L1, "port"_L1)}) {
            if (into.contains(from)) object.insert(to, into.take(from));
        }
        if (isForCore) object.insert("allowed_ips"_L1, QJsonArray{u"0.0.0.0/0"_s, u"::/0"_s});
        if (!object.isEmpty()) into.insert("peers"_L1, QJsonArray{object});
    }

    QJsonObject wireguard::saved() const {
        auto object = Wire::Typed(u"wireguard"_s, Server::saved());
        Wireguard::Settings().write(*this, object);
        Wire::WritePart(object, u"amnezia_wg"_s, amneziaSettings());
        writePeer(object, false);
        return object;
    }

    BuildResult wireguard::build() const {
        Wire::CoreObject core(u"wireguard"_s, Server::build());
        auto &object = core.fields();
        if (!name.isEmpty()) object.insert("tag"_L1, name);
        Wireguard::Settings().build(*this, object);
        if (const auto workers = object.take("worker_count"_L1); !workers.isUndefined()) object.insert("workers"_L1, workers);
        Wire::WritePart(object, u"amnezia_wg"_s, amneziaSettings());
        writePeer(object, true);
        return core.result();
    }

    // The core looks at the keys and the settings of AmneziaWG only when it connects.
    void wireguard::check(Validation::Issues &into) const {
        Server::check(into);
        Wireguard::Settings().check(*this, into);
        Wireguard::PeerSettings().check(peer, into);
        const auto report = [&into](const QString &field, const QString &message) {
            if (!message.isEmpty()) into.append({Validation::Severity::Error, field, message, {}});
        };
        if (!peer.reserved.isEmpty()) report(u"reserved"_s, reservedProblem(reservedText(peer.reserved)));
        report(u"address"_s, address.isEmpty() ? ValidationText::tr("At least one local address is required, for example 10.0.0.2/32.")
                                               : Validation::EachItem(address.join(u','), Validation::Split::Comma, Validation::Rules::Cidr()));
        checkAmnezia(into);
    }

    SecurityInfo wireguard::security() const {
        return {QObject::tr("Encrypted"), enable_amnezia ? u"AmneziaWG"_s : QString(), SecurityLevel::Secure};
    }
} // namespace Configs
