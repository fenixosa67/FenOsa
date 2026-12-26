// FenOsa · 2026-12-23 · GPL-3.0
#include "include/database/SettingsSchema.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>

namespace Configs::SettingsSchema {
    namespace {
        struct Entry {
            const char *name;
            Member member;
            std::optional<IntRange> range = {};
        };

        // Settings that belong to the same place and ask for the same.
        struct Family {
            Scope scope;
            quint32 effects;
            std::vector<Entry> entries;
        };

// Saved under the name of the member. The others have old names, which must stay.
#define SETTING(member) {#member, &SettingsValues::member}

        std::vector<Family> families() {
            using enum Scope;
            return {
            {Portable, NoEffect, {
             {"test_url", &SettingsValues::test_latency_url}, SETTING(exit_lookup_provider),
             {"url_test_timeout_ms", &SettingsValues::url_test_timeout_ms, IntRange{0, 60000}},
             {"test_concurrent", &SettingsValues::test_concurrent, IntRange{0, 499}}, SETTING(current_group),
             SETTING(traffic_stats_retention_days), SETTING(speed_test_mode),
             {"speed_test_timeout_ms", &SettingsValues::speed_test_timeout_ms, IntRange{1, 3600000}}, SETTING(simple_dl_url),
             SETTING(net_use_proxy), SETTING(net_insecure), {"user_agent2", &SettingsValues::user_agent},
             SETTING(sub_tls_version), SETTING(sub_http_version), SETTING(sub_clear), SETTING(sub_send_hwid),
             SETTING(sub_custom_hwid_params), SETTING(allow_stopping_active_profile), SETTING(remember_id),
             SETTING(route_auto_update_last), SETTING(warp_tos_accepted), SETTING(warp_api_hosts), SETTING(warp_api_tls_fragment),
             SETTING(warp_api_tls_record_fragment), SETTING(warp_api_tls_fragment_fallback_delay), SETTING(xray_geoip_url),
             SETTING(xray_geosite_url), SETTING(show_config_security),
             SETTING(disable_traffic_aggregation)}},
            {Portable, RestartProfile, {
             SETTING(direct_test_url), SETTING(mux_protocol), SETTING(mux_padding), SETTING(mux_mode), SETTING(mux_concurrency),
             SETTING(mux_max_connections), SETTING(mux_min_streams), SETTING(mux_brutal), SETTING(mux_brutal_up_mbps),
             SETTING(mux_brutal_down_mbps), SETTING(mux_default_on), SETTING(fragment_implementation),
             SETTING(fragment_default_on), SETTING(fragment_size), SETTING(fragment_sleep), SETTING(tls_tricks_default_on),
             SETTING(tls_spoof), SETTING(tls_spoof_method), SETTING(tls_spoof_default_on), SETTING(h2_idle_timeout),
             SETTING(h2_keep_alive_period), SETTING(h2_stream_receive_window), SETTING(h2_connection_receive_window),
             SETTING(h2_max_concurrent_streams), SETTING(quic_initial_packet_size), SETTING(quic_disable_path_mtu_discovery),
             SETTING(enable_stats), SETTING(utlsFingerprint), SETTING(use_mozilla_certs), SETTING(proxy_scheme),
             SETTING(xray_mux_concurrency), SETTING(xray_mux_max_connections), SETTING(xray_mux_xudp_concurrency),
             SETTING(xray_mux_xudp_proxy_udp443), SETTING(xray_mux_default_on), SETTING(xray_use_system_ca),
             SETTING(xray_vless_preference), SETTING(skip_cert)}},
            {Portable, UiTrayIcon, {
             SETTING(use_custom_icons), SETTING(follow_status_in_taskbar)}},
            {Portable, Periodic, {
             SETTING(sub_auto_update), SETTING(sub_respect_server_interval), SETTING(route_auto_update)}},
            {Portable, RestartRouting, {
             SETTING(current_route_id), SETTING(remote_dns), SETTING(remote_dns_disable_ipv6), SETTING(direct_dns),
             SETTING(direct_dns_disable_ipv6), SETTING(dns_cache_capacity), SETTING(dns_disable_cache),
             SETTING(dns_disable_expire), SETTING(dns_persist_cache), SETTING(dns_reverse_mapping), SETTING(enable_dns_routing),
             SETTING(use_dns_object), SETTING(dns_object), SETTING(dns_final_out), SETTING(dns_optimistic),
             SETTING(dns_optimistic_timeout), SETTING(dns_query_timeout), SETTING(dns_use_hosts), SETTING(dns_predefined_enable),
             SETTING(dns_predefined_rules), {"domain_strategy", &SettingsValues::resolve_domain_strategy},
             {"outbound_domain_strategy", &SettingsValues::default_domain_strategy}, SETTING(ruleset_mirror),
             SETTING(adblock_enable), {"fakedns", &SettingsValues::fake_dns}, SETTING(fakeip_disable_ipv6), SETTING(exit_through),
             SETTING(warp_private_key), SETTING(warp_public_key), SETTING(warp_ifc_addrs), SETTING(warp_ep),
             SETTING(warp_reserved), SETTING(warp_mode), SETTING(warp_amnezia_packets), SETTING(warp_masque_private_key),
             SETTING(warp_masque_peer_public_key), SETTING(warp_masque_ep), SETTING(warp_masque_ifc_addrs),
             SETTING(warp_masque_sni), SETTING(warp_masque_http_mode)}},
            {Host, NoEffect, {
             {"main_window_geometry", &SettingsValues::mainWindowGeometry}, SETTING(theme), SETTING(font), SETTING(mw_size),
             SETTING(start_minimal), SETTING(log_file_level), SETTING(fenosa_scheme), SETTING(fenosa_mode),
             SETTING(fenosa_https_only), SETTING(fenosa_proxy_password), SETTING(url_scheme_mirror),
             SETTING(url_scheme_auto_register), SETTING(file_assoc_mirror), SETTING(file_assoc_auto_register),
             SETTING(reset_proxy_on_disable_sp), {"system_proxy_enabled", &SettingsValues::remember_system_proxy},
             {"tun_mode_enabled", &SettingsValues::remember_tun}, SETTING(windows_set_admin), SETTING(disable_privilege_req),
             SETTING(backup_parts), {"extra_core_paths", &SettingsValues::extraCorePaths}, SETTING(max_log_line),
             SETTING(ui_animations), SETTING(remember_enable)}},
            {Host, RestartProfile, {
             SETTING(log_level), SETTING(tls_engine), SETTING(disable_mixed_inbound),
             {"inbound_socks_port", &SettingsValues::inbound_socks_port, IntRange{1, 65535}}, SETTING(random_inbound_port),
             SETTING(custom_inbound), SETTING(inbound_auth), SETTING(inbound_user), SETTING(inbound_pass), SETTING(enable_ntp),
             SETTING(ntp_server_address), SETTING(ntp_server_port), SETTING(ntp_interval), SETTING(ntp_outbound),
             SETTING(core_box_clash_api), SETTING(core_box_clash_listen_addr), SETTING(core_box_clash_api_secret),
             SETTING(core_box_api_secret), {"core_dns_in_port", &SettingsValues::core_dns_in_port, IntRange{1, 65535}},
             SETTING(core_dns_in_lan), SETTING(xray_log_level), SETTING(inbound_address), SETTING(core_box_api_port),
             {"core_memory_mib", &SettingsValues::core_memory_mib, IntRange{128, 2048}}, SETTING(core_memory_unlimited),
             {"connection_idle_seconds", &SettingsValues::connection_idle_seconds, IntRange{30, 3600}},
             {"tcp_connection_limit", &SettingsValues::tcp_connection_limit, IntRange{0, 65535}},
             {"udp_connection_limit", &SettingsValues::udp_connection_limit, IntRange{0, 65535}}}},
            {Host, UiTray, {
             SETTING(disable_tray)}},
            {Host, RestartProgram, {
             SETTING(language)}},
            {Host, UiTrayIcon, {
             SETTING(monochrome_tray_icon)}},
            {Host, AutoRun, {
             {"disable_win_admin", &SettingsValues::disable_run_admin}}},
            {Host, RestartProfile | RestartTun | KillSwitch, {
             SETTING(kill_switch)}},
            {Host, RemoteApi, {
             SETTING(remote_api_enable), SETTING(remote_api_lan), SETTING(remote_api_admin_lan), SETTING(remote_api_port),
             SETTING(remote_api_key), SETTING(remote_api_allow)}},
            {Host, RestartTun | KillSwitch, {
             SETTING(enable_tun_routing), SETTING(vpn_strict_route), SETTING(vpn_auto_redirect), SETTING(vpn_l3_bridge),
             {"vpn_mtu", &SettingsValues::vpn_mtu, IntRange{1000, 10000}}, SETTING(disable_private_range_bypass),
             SETTING(vpn_private_ranges), SETTING(vpn_ipv6), SETTING(vpn_tun_ipv4_cidr), SETTING(vpn_tun_ipv6_cidr)}},
            {Host, RestartRouting, {
             SETTING(core_box_underlying_dns), SETTING(traffic_sniffing)}},
            {Device, NoEffect, {
             SETTING(webdav_server), SETTING(webdav_user), SETTING(webdav_pass), SETTING(webdav_path), SETTING(webdav_use_proxy),
             SETTING(device_id), SETTING(device_name)}},
            };
        }

#undef SETTING

        QString compact(const QJsonDocument &json) { return QString::fromUtf8(json.toJson(QJsonDocument::Compact)); }

        QString written(bool value) { return value ? QStringLiteral("true") : QStringLiteral("false"); }
        QString written(int value) { return QString::number(value); }
        QString written(qint64 value) { return QString::number(value); }
        QString written(const QString &value) { return value; }
        QString written(const QStringList &value) { return compact(QJsonDocument(QJsonArray::fromStringList(value))); }
        QString written(XrayVless value) { return written(static_cast<int>(value)); }

        void read(bool &value, const QString &text) { value = text == u"true" || text == u"1"; }
        void read(int &value, const QString &text) { value = text.toInt(); }
        void read(qint64 &value, const QString &text) { value = text.toLongLong(); }
        void read(QString &value, const QString &text) { value = text; }
        void read(QStringList &value, const QString &text) {
            const auto json = QJsonDocument::fromJson(text.toUtf8());
            if (!json.isArray()) return;
            value.clear();
            for (const auto &item : json.array()) value << item.toString();
        }
        void read(XrayVless &value, const QString &text) { value = static_cast<XrayVless>(text.toInt()); }
    }

    const std::vector<Key> &Keys() {
        static const auto all = [] {
            std::vector<Key> keys;
            for (const auto &[scope, effects, entries] : families())
                for (const auto &[name, member, range] : entries) keys.push_back({QString::fromLatin1(name), member, scope, effects, range});
            return keys;
        }();
        return all;
    }

    const Key *Find(const QString &name) {
        static const auto byName = [] {
            QHash<QString, const Key *> keys;
            for (const auto &key : Keys()) keys.insert(key.name, &key);
            return keys;
        }();
        return byName.value(name);
    }

    QStringList KeysIn(Scope scope) {
        QStringList names;
        for (const auto &key : Keys())
            if (key.scope == scope) names << key.name;
        return names;
    }

    quint32 EffectsOf(const QStringList &names) {
        quint32 effects = NoEffect;
        for (const auto &name : names)
            if (const auto *key = Find(name)) effects |= key->effects;
        return effects;
    }

    QString Serialize(const SettingsValues &values, const Key &key) {
        return std::visit([&](auto member) { return written(values.*member); }, key.member);
    }

    void Parse(SettingsValues &values, const Key &key, const QString &text) {
        std::visit([&](auto member) { read(values.*member, text); }, key.member);
    }

    QStringList Diff(const SettingsValues &a, const SettingsValues &b) {
        QStringList names;
        for (const auto &key : Keys())
            if (std::visit([&](auto member) { return a.*member != b.*member; }, key.member)) names << key.name;
        return names;
    }

    void Copy(const SettingsValues &from, SettingsValues &to, const QStringList &names) {
        for (const auto &name : names)
            if (const auto *key = Find(name)) std::visit([&](auto member) { to.*member = from.*member; }, key->member);
    }
}
