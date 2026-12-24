// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/outbounds/HysteriaSettings.h"

#include "include/configs/ParseDiagnostics.h"
#include "include/configs/outbounds/HysteriaRules.h"
#include "include/validation/ValidationText.h"

namespace Configs {
    using namespace Qt::StringLiterals;

    namespace {
        using HysteriaSetting = Wire::Setting<hysteria>;

        HysteriaSetting hopSetting(const char *key, QString hysteria::*field) {
            return HysteriaSetting(key, field).taken(&HysteriaHopText).tidied(&HysteriaHop).may(Validation::Rules::Duration());
        }
    }

    const Wire::Table<hysteria> &HysteriaSettings(bool isFirst) {
        static const Wire::Table<hysteria> first{
            hopSetting("hop_interval", &hysteria::hop_interval),
            HysteriaSetting("up_mbps", &hysteria::up_mbps).onlyInJson(),
            HysteriaSetting("down_mbps", &hysteria::down_mbps).onlyInJson(),
            HysteriaSetting("obfs", &hysteria::obfs).inLinks("obfsParam"),
        };
        static const Wire::Table<hysteria> second{
            hopSetting("hop_interval", &hysteria::hop_interval),
            hopSetting("hop_interval_max", &hysteria::hop_interval_max),
            HysteriaSetting("up_mbps", &hysteria::up_mbps).onlyInJson(),
            HysteriaSetting("down_mbps", &hysteria::down_mbps).onlyInJson(),
            HysteriaSetting("password", &hysteria::password).onlyInJson(),
            HysteriaSetting("bbr_profile", &hysteria::bbr_profile).trimmed().may(Validation::Rules::OneOf(hysteriaProfiles)),
            HysteriaSetting("disable_chrome_parrot", &hysteria::disable_chrome_parrot),
        };
        return isFirst ? first : second;
    }

    const Wire::Table<hysteria> &HysteriaDisguise() {
        // 3x-ui spells the sizes as v2rayN does.
        static const Wire::Table<hysteria> table(u"obfs"_s, {
            HysteriaSetting("type", &hysteria::obfs_type).inLinks("obfs").tidied(&HysteriaDisguiseName),
            HysteriaSetting("password", &hysteria::obfs).inLinks("obfs-password"),
            HysteriaSetting("min_packet_size", &hysteria::min_packet_size).readAs({u"minPacketSize"_s, u"min_packet_size"_s}).may(Validation::Rules::Int(0, 2048)),
            HysteriaSetting("max_packet_size", &hysteria::max_packet_size).readAs({u"maxPacketSize"_s, u"max_packet_size"_s}).may(Validation::Rules::Int(0, 2048)),
        });
        return table;
    }

    const Wire::Table<hysteria> &HysteriaRealm() {
        static const Wire::Table<hysteria> table(u"realm"_s, {
            HysteriaSetting("server_url", &hysteria::realm_server_url).trimmed(),
            HysteriaSetting("token", &hysteria::realm_token),
            HysteriaSetting("realm_id", &hysteria::realm_id),
            HysteriaSetting("ip_version", &hysteria::realm_ip_version).may(Validation::Rules::OneOf({u"0"_s, u"4"_s, u"6"_s}))
                .when([](const hysteria &server) { return server.realm_ip_version == 4 || server.realm_ip_version == 6; }),
        });
        return table;
    }

    const Wire::Table<hysteria> &HysteriaPortMapping() {
        static const Wire::Table<hysteria> table(u"realm.port_mapping"_s, {
            HysteriaSetting("enabled", &hysteria::realm_port_mapping),
            HysteriaSetting("timeout", &hysteria::realm_port_mapping_timeout).trimmed().may(Validation::Rules::Duration()),
            HysteriaSetting("lifetime", &hysteria::realm_port_mapping_lifetime).trimmed().may(Validation::Rules::Duration()),
        });
        return table;
    }

    const QList<HysteriaAuthForm> &HysteriaAuthForms() {
        static const QList<HysteriaAuthForm> forms{
            {u"BASE64"_s, u"auth"_s, u"auth_base64"_s},
            {u"STRING"_s, u"auth_str"_s, u"auth"_s},
        };
        return forms;
    }

    QString HysteriaHopText(const QJsonValue &time) {
        return time.toVariant().toString().trimmed();
    }

    QString WindowInBytes(const QString &window) {
        bool isNumber = false;
        const auto bytes = window.trimmed().toULongLong(&isNumber);
        return isNumber && bytes > 0 ? QString::number(bytes) : QString();
    }

    void TakeFirstQuic(Quic &quic, const QString &connectionWindow, const QString &streamWindow, bool isMtuFixed) {
        const auto fill = [](QString &window, const QString &given) {
            if (const auto bytes = WindowInBytes(given); !bytes.isEmpty() && window.trimmed().isEmpty()) window = bytes;
        };
        fill(quic.connection_receive_window, connectionWindow);
        fill(quic.stream_receive_window, streamWindow);
        if (isMtuFixed) quic.disable_path_mtu_discovery = true;
    }

    void RefuseHysteriaTransport(const QString &name, const QString &field) {
        const auto transport = name.trimmed().toLower();
        if (transport.isEmpty() || transport == "udp"_L1) return;
        ParseDiag::Error(field, ValidationText::tr("Only the udp protocol is supported, so this server cannot be reached."), name);
    }
} // namespace Configs
