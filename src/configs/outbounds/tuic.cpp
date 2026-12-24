// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/tuic.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/clash/Entry.h"
#include "include/configs/common/utils.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        // Profiles of early versions hold the words of the list box ("New Reno"), not the core's names.
        QString congestionName(const QString &text) {
            return LegacyComboValue(text, ccAlgorithms);
        }

        // The core would silently take any other mode for "native".
        QString relayModeName(const QString &text) {
            static const QStringList modes{u"native"_s, u"quic"_s};
            const auto mode = LegacyComboValue(text, modes);
            if (modes.contains(mode)) return mode;
            const auto given = text.trimmed();
            if (!given.isEmpty() && ParseDiag::Active()) AcceptOptional(u"udp_relay_mode"_s, Validation::OneOf(given, modes), text);
            return {};
        }

        const Wire::Table<tuic> &tuicSettings() {
            using Wire::Setting;
            namespace Rules = Validation::Rules;
            static const Wire::Table<tuic> table{
                Setting("uuid", &tuic::uuid).onlyInJson().must(Rules::Uuid()).secret(),
                Setting("password", &tuic::password).onlyInJson(),
                Setting("congestion_control", &tuic::congestion_control).tidied(&congestionName).may(Rules::OneOf(ccAlgorithms)),
                Setting("udp_relay_mode", &tuic::udp_relay_mode).tidied(&relayModeName).when([](const tuic &server) { return !server.udp_over_stream; }),
                Setting("udp_over_stream", &tuic::udp_over_stream),
                Setting("zero_rtt_handshake", &tuic::zero_rtt_handshake),
                Setting("heartbeat", &tuic::heartbeat).trimmed().may(Rules::Duration()),
            };
            return table;
        }
    }

    bool tuic::readLink(const Wire::LinkIn &from) {
        if (!from.isValid()) return false;
        Server::readLink(from);
        if (server_port == 0) server_port = 443;
        std::tie(uuid, password) = UserInfoPair(from.url());
        tuicSettings().read(*this, from);
        tls.readLink(from);
        tls.enabled = true;
        quic.readLink(from);
        return !uuid.isEmpty() && !server.isEmpty();
    }

    bool tuic::readSaved(const QJsonObject &object) {
        if (object.value("type"_L1).toString() != "tuic"_L1) return false;
        Server::readSaved(object);
        tuicSettings().read(*this, object);
        Wire::ReadPart(object, u"tls"_s, tls);
        quic.readSaved(object);
        return true;
    }

    bool tuic::readClash(const clash::Entry &entry) {
        if (entry.type != "tuic") return false;
        Server::readClash(entry);
        uuid = QString::fromStdString(entry.uuid);
        if (uuid.trimmed().isEmpty()) {
            ParseDiag::Error(u"uuid"_s, ValidationText::tr("Missing UUID. TUIC v4 (token authentication) is not supported; only TUIC v5 servers work."));
            return false;
        }
        password = QString::fromStdString(entry.password);
        if (!entry.ip.empty()) server = QString::fromStdString(entry.ip);

        // The settings with a rule go the way of a saved profile, under the names they have there.
        QJsonObject named{{u"udp_over_stream"_s, bool(entry.udp_over_stream)}, {u"zero_rtt_handshake"_s, bool(entry.reduce_rtt)}};
        if (!entry.congestion_controller.empty()) named.insert(u"congestion_control"_s, QString::fromStdString(entry.congestion_controller));
        if (!entry.udp_relay_mode.empty()) named.insert(u"udp_relay_mode"_s, QString::fromStdString(entry.udp_relay_mode));
        if (entry.heartbeat_interval > 0) named.insert(u"heartbeat"_s, QString::number(entry.heartbeat_interval) + "ms"_L1);
        tuicSettings().read(*this, named);

        tls.readClash(entry);
        tls.enabled = true;
        tls.disable_sni = entry.disable_sni;
        // What Clash clients offer when nothing is set, and what TUIC servers wait for.
        if (tls.alpn.isEmpty()) tls.alpn = QStringList{u"h3"_s};

        // In spite of its name recv-window-conn is the window of a stream there, and recv-window that of the connection.
        const auto window = [](int first, int second, QString &into) {
            if (const int size = first > 0 ? first : second; size > 0) into = QString::number(size);
        };
        window(entry.recv_window_conn, entry.recv_window_conn1, quic.stream_receive_window);
        window(entry.recv_window, entry.recv_window1, quic.connection_receive_window);
        if (entry.disable_mtu_discovery) quic.disable_path_mtu_discovery = true;
        return true;
    }

    QString tuic::link() const {
        Wire::LinkOut out(u"tuic"_s, *this);
        out.user(uuid, password);
        tuicSettings().write(*this, out.query());
        tls.writeLink(out.query());
        quic.writeLink(out.query());
        return out.text();
    }

    QJsonObject tuic::saved() const {
        auto object = Wire::Typed(u"tuic"_s, Server::saved());
        tuicSettings().write(*this, object);
        if (tls.enabled) Wire::WritePart(object, u"tls"_s, tls.saved());
        mergeJsonObjects(object, quic.saved());
        return object;
    }

    BuildResult tuic::build() const {
        Wire::CoreObject core(u"tuic"_s, Server::build());
        tuicSettings().build(*this, core.fields());
        if (tls.enabled) core.put(u"tls"_s, tls.build());
        core.merge(quic.build());
        return core.result();
    }

    QString tuic::typeName() const {
        return u"TUIC"_s;
    }

    SecurityInfo tuic::security() const {
        return SecurityOf(activeTls(), u"QUIC"_s);
    }

    void tuic::check(Validation::Issues &into) const {
        Server::check(into);
        tuicSettings().check(*this, into);
    }
} // namespace Configs
