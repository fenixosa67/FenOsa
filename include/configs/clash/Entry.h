// FenOsa · 2026-12-23 · GPL-3.0
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "include/configs/clash/Values.h"

// One entry of a Clash document's `proxies`. A field is named like its key, with '_' for '-'. An empty text, a zero or a
// false means "not set"; std::optional is used where mihomo tells a missing key from an empty one.
namespace clash {
    struct Ech {
        Flag enable;
        std::string config, query_server_name;
    };

    struct Reality {
        std::string public_key, short_id;
        Flag support_x25519mlkem768;
    };

    struct Brutal {
        Flag enabled;
        std::string up, down;
    };

    struct Smux {
        Flag enabled, padding, only_tcp;
        Number max_connections, max_streams, min_streams;
        std::string protocol;
        std::optional<Brutal> brutal_opts;
    };

    // --- Transports ---

    struct WebSocket {
        std::string path, early_data_header_name;
        TextTable headers;
        Number max_early_data;
        Flag v2ray_http_upgrade, v2ray_http_upgrade_fast_open;
    };

    struct Http {
        std::string method;
        Texts path;
        TextListTable headers;
    };

    struct Http2 {
        std::string path;
        Texts host;
    };

    struct Grpc {
        std::string grpc_service_name, grpc_user_agent;
        Number ping_interval;
    };

    struct XhttpReuse {
        std::string max_concurrency, max_connections;
        std::string c_max_reuse_times, h_max_request_times, h_max_reusable_secs, h_keep_alive_period;
    };

    // The separate download leg. What is unset is taken from the proxy itself, as mihomo does.
    struct XhttpDownload {
        std::string mode;
        std::optional<std::string> host, path, server, servername, client_fingerprint;
        std::optional<TextTable> headers;
        std::optional<Number> port;
        std::optional<Flag> tls, skip_cert_verify;
        std::optional<Texts> alpn;
        // fingerprint is the pin of the server's certificate, certificate and private_key are the client's own.
        std::optional<std::string> fingerprint, certificate, private_key, name_cert_verify;
        std::optional<Ech> ech_opts;
        std::optional<Reality> reality_opts;
        bool has_shadow_tls_opts = false, has_restls_opts = false, has_jls_opts = false; // as in Entry
        Flag x_padding_obfs_mode;
        std::string x_padding_key, x_padding_header, x_padding_placement, x_padding_method;
        XhttpReuse reuse_settings;
    };

    struct Xhttp {
        std::string host, path, mode;
        TextTable headers;
        Flag no_grpc_header, x_padding_obfs_mode;
        std::string x_padding_bytes, x_padding_key, x_padding_header, x_padding_placement, x_padding_method;
        std::string uplink_http_method, uplink_data_placement, uplink_data_key, uplink_chunk_size;
        // Also read as session-id-*, which 3x-ui writes; mihomo's own names win.
        std::string session_placement, session_key, session_table, session_length;
        std::string seq_placement, seq_key;
        std::string sc_max_each_post_bytes, sc_min_posts_interval_ms;
        XhttpReuse reuse_settings;
        bool has_download_settings = false;
        XhttpDownload download_settings;
    };

    // --- Shadowsocks plugins ---

    struct SimpleObfs {
        std::string mode, host;
    };

    struct V2rayPlugin {
        std::string mode, host, path;
        std::optional<Flag> mux; // on in mihomo unless set
        TextTable headers;
        Flag tls, skip_cert_verify;
        std::string fingerprint, certificate, private_key, name_cert_verify;
        std::optional<Ech> ech_opts;
        Flag v2ray_http_upgrade, v2ray_http_upgrade_fast_open;
    };

    struct ShadowTlsPlugin {
        std::string host, password;
        Number version{2};
        std::optional<Texts> alpn; // h2 and http/1.1 in mihomo unless set
        Flag skip_cert_verify;
        std::string fingerprint, certificate, private_key, name_cert_verify;
    };

    // --- Parts of single protocols ---

    // Trojan-Go's Shadowsocks layer inside the Trojan stream.
    struct TrojanShadowsocks {
        Flag enabled;
        std::string method, password;
    };

    // Hysteria 2's meeting point; the TLS fields belong to server_url.
    struct Realm {
        Flag enable, skip_cert_verify;
        std::string server_url, token, realm_id, sni;
        Texts stun_servers, alpn;
        std::string name_cert_verify, fingerprint, certificate, private_key;
    };

    struct WireguardPeer {
        std::string server, ip, ipv6, public_key, pre_shared_key;
        Number port;
        std::optional<Reserved> reserved;
        std::vector<std::string> allowed_ips;
    };

    // Numbers stay text here: the WireGuard profile checks them like the ones of a link.
    struct Amnezia {
        std::string version;
        std::string jc, jmin, jmax;
        std::string s1, s2, s3, s4;
        std::string h1, h2, h3, h4;
        std::string i1, i2, i3, i4, i5;
        std::string j1, j2, j3, itime; // version 1.5 only
        std::string header_protection_key, content_padding_addition;
        std::string rekey_after_time, rekey_timeout, reject_after_time, keepalive_timeout, max_handshake_attempts;
        Flag random_trailers, disable_cookies;
    };

    struct Entry {
        std::string name, type, server;
        Number port;

        // --- Dialing ---
        std::string dialer_proxy, interface_name, ip_version;
        Number routing_mark;
        Flag tfo, mptcp;
        // mihomo leaves UDP off by default and lets later rules take it, which sing-box cannot do, so only an explicit false
        // turns UDP off here: has_udp tells that the key holds a readable value.
        Flag udp;
        bool has_udp = false;
        Flag udp_over_tcp;
        Number udp_over_tcp_version;
        Smux smux;

        // --- Credentials ---
        std::string username, password, uuid, token, psk;
        std::string cipher, encryption;
        std::string private_key, private_key_passphrase, public_key, pre_shared_key;

        // --- TLS ---
        Flag tls, skip_cert_verify, disable_sni;
        std::string sni, servername, name_cert_verify, client_fingerprint;
        std::string fingerprint; // the pin of the server's certificate
        std::string certificate; // the client's own, with private_key
        Texts alpn;
        std::optional<Ech> ech_opts;
        Reality reality_opts;
        // Set when mihomo would wrap TLS in one of these, or could not read their options.
        bool has_shadow_tls_opts = false, has_restls_opts = false, has_jls_opts = false, has_tlsmirror_opts = false;

        // --- Transports ---
        std::string network;
        WebSocket ws_opts;
        TextTable ws_headers;
        Http http_opts;
        Http2 h2_opts;
        Grpc grpc_opts;
        Xhttp xhttp_opts;
        TextTable headers; // of an http proxy

        // --- VMess, VLESS, Trojan ---
        Number alterId;
        Flag global_padding, authenticated_length, packet_addr, xudp;
        std::string packet_encoding, flow;
        TrojanShadowsocks ss_opts;

        // --- Shadowsocks, ShadowsocksR, Snell ---
        std::string plugin;
        V2rayPlugin plugin_opts; // simple-obfs fills mode and host only
        ShadowTlsPlugin shadow_tls_plugin;
        std::string obfs, obfs_param, protocol, protocol_param;
        SimpleObfs obfs_opts;
        Number version;
        Flag reuse;

        // --- Hysteria, TUIC and other QUIC protocols ---
        std::string up, down, ports, hop_interval;
        Number up_speed, down_speed;
        std::string auth; // Hysteria's base64 secret; OpenVPN's digest
        // The fields with a 1 hold only the spelling with '_', which the field without it reads as well.
        std::string auth_str, auth_str1;
        Number recv_window, recv_window1, recv_window_conn, recv_window_conn1;
        std::string obfs_protocol, obfs_password;
        Number obfs_min_packet_size, obfs_max_packet_size;
        Flag fast_open, disable_mtu_discovery;
        std::string congestion_controller, bbr_profile;
        Number cwnd, udp_mtu, handshake_timeout;
        std::optional<Realm> realm_opts;
        // Byte counts that may be larger than a Number.
        std::string initial_stream_receive_window, max_stream_receive_window;
        std::string initial_connection_receive_window, max_connection_receive_window;
        std::string udp_relay_mode;
        Flag udp_over_stream, reduce_rtt, quic, health_check;
        Number udp_over_stream_version, heartbeat_interval, request_timeout;
        Number max_udp_relay_packet_size, max_open_streams;

        // --- AnyTLS ---
        Number idle_session_check_interval, idle_session_timeout, min_idle_session;

        // --- Mieru, MASQUE, Sudoku and the like ---
        std::string port_range, transport, multiplexing, traffic_pattern, handshake_mode, mode, uri, client_metadata;

        // --- SSH ---
        Texts host_key, host_key_algorithms;

        // --- WireGuard ---
        std::string ip, ipv6;
        std::optional<Reserved> reserved;
        std::vector<WireguardPeer> peers;
        std::string persistent_keepalive, keepalive;
        Number workers, mtu;
        std::optional<Amnezia> amnezia_wg_option;
        // The noise of an Xray fork, which converters copy into Clash entries.
        std::string wnoise, wnoisecount, wpayloadsize;

        // --- OpenVPN ---
        std::string proto, dev, comp_lzo, data_ciphers_fallback;
        Texts data_ciphers;
        std::string ca, cert, key, tls_auth, key_direction, tls_crypt, tls_crypt_v2;
        Number ping, ping_restart;

        // --- Tailscale ---
        std::string hostname, auth_key, control_url, exit_node;
        Flag ephemeral;
        std::optional<Flag> accept_routes, exit_node_allow_lan_access; // Tailscale's own defaults unless set
    };

    // The name the profile classes still know an entry by.
    using Proxies = Entry;

    // mihomo runs these in place of the entry's own TLS handshake, or inside it; FenOsa cannot. Reports the first one that is
    // set, as an error of the current import.
    bool ReportTlsWrapper(const Entry &entry, const char *protocol);
} // namespace clash
