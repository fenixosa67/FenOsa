// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include "include/database/Choices.h"

#include <QString>
#include <QStringList>

namespace Configs {
    // Networks that go around the tunnel. This computer itself (127.0.0.0/8) must not be here: both cores and the local DNS server
    // talk to each other there.
    inline QStringList defaultTunPrivateRanges() {
        return {"10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "169.254.0.0/16", "224.0.0.0/4", "fc00::/7", "fe80::/10", "ff00::/8"};
    }

    constexpr int defaultTunMtu = 1500;
    // That of both cores as well.
    constexpr int defaultConnectionIdleSeconds = 300;

    // All settings that are saved, with the values of a new installation. SettingsSchema knows how each is saved. A window may
    // edit a copy and give it back.
    struct SettingsValues {
        // --- The simple interface

        int fenosa_scheme = 0; // colours: those of the system, light, dark
        int fenosa_mode = 1;   // Fenosa::Mode
        bool fenosa_https_only = true;     // for subscriptions
        bool fenosa_proxy_password = true; // guards the local port as long as only Tun Mode needs it

        // --- Windows

        QString theme = "0";
        int language = 0;
        QString font;
        bool ui_animations = true;
        bool start_minimal = false;
        QString mainWindowGeometry;
        QString mw_size;
        bool show_config_security = false;

        // --- Tray and system

        bool disable_tray = false;
        bool use_custom_icons = false;
        bool follow_status_in_taskbar = true;
#ifdef Q_OS_MACOS
        bool monochrome_tray_icon = true;
#else
        bool monochrome_tray_icon = false;
#endif
        // What was last registered with the system for links and files, so that the start registers again only after a change.
        QString url_scheme_mirror;
        bool url_scheme_auto_register = false; // in fact UrlScheme_AutoRegisterByDefault()
        QString file_assoc_mirror;
        bool file_assoc_auto_register = false;
        bool windows_set_admin = false;
        bool disable_run_admin = false;
        bool disable_privilege_req = false;

        // --- What to begin with at the next start

        bool remember_enable = true; // databases of earlier versions have a row with their own value
        int remember_id = NoProfileId;
        bool remember_system_proxy = false;
        bool remember_tun = false;
        int current_group = 0;

        // --- Log

        QString log_level = "info"; // of the core, in the window
        QString log_file_level = "debug"; // of the program, in the file
        int max_log_line = 500;

        // --- Tests of servers

        int test_concurrent = 20; // 0: as many as the core can
        QString test_latency_url = "http://cp.cloudflare.com/";
        int url_test_timeout_ms = 5000;
        // Asked for without a proxy. Empty: the system tells whether there is a network.
        QString direct_test_url;
        int speed_test_mode = static_cast<int>(SpeedTest::Full);
        int speed_test_timeout_ms = 5000;
        QString simple_dl_url = "http://cachefly.cachefly.net/5mb.test";
        // Who tells the exit address, by the names of the core (iptest.go). Only a test that the user starts asks.
        QString exit_lookup_provider = "auto";

        // --- Statistics

        bool enable_stats = true;
        bool disable_traffic_aggregation = false;
        int traffic_stats_retention_days = 90; // for the traffic by the hour

        // --- Subscriptions and other downloads

        QString user_agent; // empty: SettingsRepo::GetUserAgent
        bool net_use_proxy = false;
        bool net_insecure = false;
        int sub_tls_version = 0;  // Configs::subTlsVersion
        int sub_http_version = 0; // Configs::subHttpVersion
        int sub_auto_update = 5; // minutes; negative: off
        bool sub_respect_server_interval = false;
        bool sub_clear = false;
        bool sub_send_hwid = false;
        QString sub_custom_hwid_params;
        bool allow_stopping_active_profile = false;

        // --- Connections to servers

        bool skip_cert = false;
        QString utlsFingerprint;
        QString tls_engine; // Configs::tlsEngineSystem or empty for that of Go
        bool use_mozilla_certs = false;

        bool mux_default_on = false;
        QString mux_protocol = "smux";
        bool mux_padding = false;
        QString mux_mode = "max_streams"; // or "max_connections"
        int mux_concurrency = 8;          // for the first one
        int mux_max_connections = 4;      // for the second one, as is the next
        int mux_min_streams = 4;
        bool mux_brutal = false;
        int mux_brutal_up_mbps = 0;
        int mux_brutal_down_mbps = 0;

        bool fragment_default_on = false;
        QString fragment_implementation = "built-in"; // "custom": Hiddify's, for which are the next two
        QString fragment_size = "10-100"; // bytes
        QString fragment_sleep = "2-5";   // milliseconds
        bool tls_tricks_default_on = false; // mixes big and small letters in the name of the server

        // For servers that do not say it themselves: the name to show instead, and why the real server does not mind.
        bool tls_spoof_default_on = false;
        QString tls_spoof;
        QString tls_spoof_method;

        // HTTP/2, also for QUIC. Empty and 0 leave it to the core.
        QString h2_idle_timeout;
        QString h2_keep_alive_period;
        QString h2_stream_receive_window;
        QString h2_connection_receive_window;
        int h2_max_concurrent_streams = 0;
        int quic_initial_packet_size = 0;
        bool quic_disable_path_mtu_discovery = false;

        // --- The local proxy

        bool disable_mixed_inbound = false;
        QString inbound_address = "127.0.0.1";
        int inbound_socks_port = 12080; // for HTTP as well
        bool random_inbound_port = false;
        bool inbound_auth = false;
        QString inbound_user;
        QString inbound_pass;
        QString custom_inbound = "{\"inbounds\": []}";
        QString proxy_scheme = "{ip}:{port}";
        bool reset_proxy_on_disable_sp = false;

        // --- Tun Mode

        bool enable_tun_routing = false;
        bool vpn_strict_route = true;
        bool vpn_auto_redirect = true; // Linux; keeps this computer from being a gateway for others
        bool vpn_l3_bridge = false;    // for UDP and ICMP; TCP has to be looked into, which it does not allow
        int vpn_mtu = defaultTunMtu;
        bool vpn_ipv6 = false;
        QString vpn_tun_ipv4_cidr = "172.19.0.1/24";
        QString vpn_tun_ipv6_cidr = "fdfe:dcba:9876::1/96";
        bool disable_private_range_bypass = false;
        QStringList vpn_private_ranges = defaultTunPrivateRanges();
        bool kill_switch = false;

        // --- Performance

        int core_memory_mib = 2048; // a soft limit
        bool core_memory_unlimited = false;
        int connection_idle_seconds = defaultConnectionIdleSeconds;
        int tcp_connection_limit = 0; // at once; 0: as many as there are
        int udp_connection_limit = 0;
        bool traffic_sniffing = true;

        // --- Routing

        int current_route_id = 1;
        int route_auto_update = 1440; // minutes; negative: off. Only for the sets of rules that have an address
        qint64 route_auto_update_last = 0;
        int ruleset_mirror = static_cast<int>(Mirror::Cloudflare);
        bool adblock_enable = true;
        QString resolve_domain_strategy;
        QString default_domain_strategy;

        // --- DNS

        QString remote_dns = "https://8.8.8.8/dns-query";
        bool remote_dns_disable_ipv6 = false;
        QString direct_dns = "localhost";
        bool direct_dns_disable_ipv6 = false;
        QString dns_final_out = "remote";
        bool enable_dns_routing = true;
        bool fake_dns = false;
        bool fakeip_disable_ipv6 = false;
        int dns_cache_capacity = 65536;
        bool dns_disable_cache = false;
        bool dns_disable_expire = false;
        bool dns_persist_cache = false;
        bool dns_reverse_mapping = false;
        bool dns_optimistic = false;
        QString dns_optimistic_timeout;
        QString dns_query_timeout;
        bool dns_use_hosts = false;
        bool dns_predefined_enable = true;
        QStringList dns_predefined_rules = {"127.0.0.1 localhost"};
        bool use_dns_object = false; // instead of all the above
        QString dns_object;

        // --- Time

        bool enable_ntp = false;
        QString ntp_server_address;
        int ntp_server_port = 0;
        QString ntp_interval;
        QString ntp_outbound = "direct"; // or "proxy"

        // --- The exit and WARP

        QString exit_through = "server"; // or "warp": Configs::ExitThrough
        bool warp_tos_accepted = false;
        QString warp_mode = "wireguard"; // "amnezia", "masque"
        QString warp_private_key;
        QString warp_public_key;
        QStringList warp_ifc_addrs;
        QString warp_ep;
        QStringList warp_reserved;
        QStringList warp_amnezia_packets; // I1 to I5
        QString warp_masque_private_key;
        QString warp_masque_peer_public_key;
        QString warp_masque_ep;
        QStringList warp_masque_ifc_addrs;
        QString warp_masque_sni = "consumer-masque.cloudflareclient.com";
        int warp_masque_http_mode = 0; // HTTP/3 and then HTTP/2, only HTTP/3, only HTTP/2
        QStringList warp_api_hosts;    // tried one after another; empty: that of Cloudflare
        // How the registration hides itself. Through the local proxy it does not.
        bool warp_api_tls_fragment = false;
        bool warp_api_tls_record_fragment = false;
        QString warp_api_tls_fragment_fallback_delay; // empty: half a second

        // --- The cores

        int core_box_clash_api = -9090; // port; negative: off
        QString core_box_clash_listen_addr = "127.0.0.1";
        QString core_box_clash_api_secret;
        int core_box_api_port = -19091; // the same, for sing-box's own API
        QString core_box_api_secret; // the service runs in any case, so SettingsRepo makes one
        QString core_box_underlying_dns;
        int core_dns_in_port = 15533;
        bool core_dns_in_lan = false;

        XrayVless xray_vless_preference = XrayVless::XhttpAndReality;
        QString xray_log_level = "warning";
        bool xray_use_system_ca = false; // besides the certificates that it brings along
        bool xray_mux_default_on = false;
        int xray_mux_concurrency = 8;
        int xray_mux_max_connections = 0;
        int xray_mux_xudp_concurrency = 16;
        QString xray_mux_xudp_proxy_udp443 = "reject";
        QString xray_geoip_url = "https://github.com/Loyalsoldier/v2ray-rules-dat/raw/release/geoip.dat";
        QString xray_geosite_url = "https://github.com/Loyalsoldier/v2ray-rules-dat/raw/release/geosite.dat";

        QStringList extraCorePaths; // of other programs that profiles start

        // --- The remote API

        bool remote_api_enable = false;
        int remote_api_port = 19095;
        QString remote_api_key;
        bool remote_api_lan = false;
        bool remote_api_admin_lan = false;
        QString remote_api_allow; // networks; empty: any computer of the local one

        // --- Backups. All but the first belong to this device and are not in the copies.

        QStringList backup_parts; // chosen the last time; empty: all
        QString webdav_server;
        QString webdav_user;
        QString webdav_pass;
        QString webdav_path = "FenOsa";
        bool webdav_use_proxy = false;
        QString device_id; // made when it is first needed
        QString device_name; // empty: that of the computer
    };
}
