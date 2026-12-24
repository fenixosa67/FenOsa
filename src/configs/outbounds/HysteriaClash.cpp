// FenOsa · 2026-12-23 · GPL-3.0
#include <QJsonArray>
#include <QRegularExpression>

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/configs/outbounds/HysteriaRules.h"
#include "include/configs/outbounds/HysteriaSettings.h"
#include "include/configs/outbounds/HysteriaSpeed.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        QStringList clashTexts(const std::vector<std::string> &items) {
            QStringList texts;
            for (const auto &item : items) texts << QString::fromStdString(item).trimmed();
            texts.removeAll(QString());
            return texts;
        }

        // Where the core has one size, Clash has the first and the largest one. The latter comes closer.
        void readClashWindow(const std::string &largest, const std::string &first, const QString &key, QString &into) {
            const bool hasLargest = !largest.empty();
            const auto window = QString::fromStdString(hasLargest ? largest : first).trimmed();
            if (window.isEmpty() || window == "0"_L1) return;
            const auto field = (hasLargest ? "max-"_L1 : "initial-"_L1) + key;
            if (AcceptOptional(field, Validation::Int(window, 1, std::numeric_limits<qint64>::max()), window)) into = window;
        }

        // TLS settings here are those of the meeting place, which the core reaches with a client of its own.
        QJsonObject realmClientFromClash(const clash::Realm &realm) {
            QJsonObject tls;
            if (const auto name = QString::fromStdString(realm.sni).trimmed(); !name.isEmpty()) tls.insert("server_name"_L1, name);
            if (realm.skip_cert_verify) tls.insert("insecure"_L1, true);
            if (const auto alpn = clashTexts(realm.alpn); !alpn.isEmpty()) tls.insert("alpn"_L1, QJsonArray::fromStringList(alpn));
            const auto pins = CertificatePinsFromLink(QString::fromStdString(realm.fingerprint), u"realm-opts.fingerprint"_s);
            if (!pins.isEmpty()) tls.insert("certificate_sha256"_L1, QJsonArray::fromStringList(pins));
            const std::pair<QString, const std::string &> unknown[]{
                {u"certificate"_s, realm.certificate}, {u"private-key"_s, realm.private_key}, {u"name-cert-verify"_s, realm.name_cert_verify}};
            for (const auto &[key, value] : unknown) {
                if (!value.empty()) ParseDiag::Warn("realm-opts."_L1 + key, ValidationText::tr("Not supported for the realm server, so it was ignored."));
            }
            return tls.isEmpty() ? QJsonObject() : QJsonObject{{u"tls"_s, tls}};
        }
    }

    bool hysteria::readClash(const clash::Entry &entry) {
        if (entry.type != "hysteria" && entry.type != "hysteria2") return false;
        protocol_version = entry.type == "hysteria" ? u"1"_s : u"2"_s;
        Server::readClash(entry);
        realm_enabled = !isFirst() && entry.realm_opts && entry.realm_opts->enable;
        if (!entry.up.empty()) up_mbps = MbpsFromText(QString::fromStdString(entry.up), u"up"_s);
        if (!entry.down.empty()) down_mbps = MbpsFromText(QString::fromStdString(entry.down), u"down"_s);
        if (!RealmActive()) {
            server_ports = HysteriaPorts(QString::fromStdString(entry.ports).replace(u'/', u',').split(u','));
            readClashHops(QString::fromStdString(entry.hop_interval).trimmed());
        }
        if (isFirst()) readFirstClash(entry);
        else readSecondClash(entry);
        tls.readClash(entry);
        tls.enabled = true;
        return true;
    }

    void hysteria::readClashHops(const QString &given) {
        const auto field = u"hop-interval"_s;
        // Seconds, "30" or "30-60" in either order. The first version has no such range.
        static const auto number = u"[\\[ \\]]*(\\d{1,18})[\\[ \\]]*"_s;
        static const QRegularExpression range(u'^' + number + "(?:-"_L1 + number + ")?$"_L1);
        const auto found = range.match(given);
        if (isFirst() || !found.hasMatch()) {
            HysteriaSettings(isFirst()).take(*this, u"hop_interval"_s, given, field);
            dropBadHops(given, {}, field);
            return;
        }
        if (server_ports.isEmpty()) return;
        const auto one = found.captured(1).toLongLong();
        const auto other = found.hasCaptured(2) ? found.captured(2).toLongLong() : one;
        // Clash takes 0 for its usual 30, and anything else below 5 for 5.
        const auto low = std::min(one, other), high = std::max(one, other);
        const auto least = low == 0 ? 30 : std::max<qint64>(low, 5);
        hop_interval = QString::number(least) + u's';
        if (high > least) hop_interval_max = QString::number(high) + u's';
    }

    // It has many settings under two names.
    void hysteria::readFirstClash(const clash::Entry &entry) {
        if (entry.up_speed > 0) up_mbps = entry.up_speed;
        if (entry.down_speed > 0) down_mbps = entry.down_speed;
        const bool isRenamed = !entry.obfs_protocol.empty();
        RefuseHysteriaTransport(QString::fromStdString(isRenamed ? entry.obfs_protocol : entry.protocol), isRenamed ? u"obfs-protocol"_s : u"protocol"_s);
        obfs = QString::fromStdString(entry.obfs);

        const auto &plain = entry.auth_str.empty() ? entry.auth_str1 : entry.auth_str;
        auth = QString::fromStdString(entry.auth.empty() ? plain : entry.auth);
        if (!auth.isEmpty()) auth_type = entry.auth.empty() ? u"STRING"_s : u"BASE64"_s;

        // In spite of its name recv-window-conn is the window of a stream there, and recv-window that of the connection.
        const int stream = entry.recv_window_conn > 0 ? entry.recv_window_conn : entry.recv_window_conn1;
        const int connection = entry.recv_window > 0 ? entry.recv_window : entry.recv_window1;
        TakeFirstQuic(quic, QString::number(connection), QString::number(stream), entry.disable_mtu_discovery);
    }

    void hysteria::readSecondClash(const clash::Entry &entry) {
        password = QString::fromStdString(entry.password);
        // Without its name there is no disguise, whatever password there is.
        obfs_type = HysteriaDisguiseName(QString::fromStdString(entry.obfs));
        obfs = QString::fromStdString(entry.obfs_password);
        if (obfs_type == "gecko"_L1) {
            const auto readSize = [](int size, const QString &field, int &into) {
                const auto text = QString::number(size);
                if (AcceptOptional(field, Validation::Int(text, 0, 2048), text)) into = size;
            };
            readSize(entry.obfs_min_packet_size, u"obfs-min-packet-size"_s, min_packet_size);
            readSize(entry.obfs_max_packet_size, u"obfs-max-packet-size"_s, max_packet_size);
            dropBadPacketSizes();
        }
        HysteriaSettings(false).take(*this, u"bbr_profile"_s, QString::fromStdString(entry.bbr_profile).toLower(), u"bbr-profile"_s);
        readClashWindow(entry.max_stream_receive_window, entry.initial_stream_receive_window, u"stream-receive-window"_s, quic.stream_receive_window);
        readClashWindow(entry.max_connection_receive_window, entry.initial_connection_receive_window, u"connection-receive-window"_s, quic.connection_receive_window);
        if (!RealmActive()) return;

        const auto &realm = *entry.realm_opts;
        realm_server_url = QString::fromStdString(realm.server_url).trimmed();
        realm_token = QString::fromStdString(realm.token);
        realm_id = QString::fromStdString(realm.realm_id);
        realm_stun_servers = clashTexts(realm.stun_servers);
        realm_http_client = realmClientFromClash(realm);
        // Clash wants an address as well, and never dials it.
        server.clear();
        server_port = 0;
    }
} // namespace Configs
