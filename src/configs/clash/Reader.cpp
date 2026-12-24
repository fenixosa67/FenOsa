// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/clash/Reader.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>
#include <utility>

#include <QByteArray>

#include "include/configs/clash/Scalars.h"

namespace clash {
    namespace {
        // Which spellings of a key mihomo accepts besides the exact one. All of them ignore the case of letters; the decoder of
        // proxies also takes '_' for '-', the one of plugin options and providers does not.
        enum class Spelling { AnyCase, AnyCaseAndDash };

        char folded(char letter, Spelling rule) {
            if (letter == '_' && rule == Spelling::AnyCaseAndDash) return '-';
            return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
        }

        bool isSameKey(std::string_view left, std::string_view right, Spelling rule) {
            return std::ranges::equal(left, right, {}, [rule](char c) { return folded(c, rule); }, [rule](char c) { return folded(c, rule); });
        }

        // A value with the key it stands under. The value is always read in place: when a copy of an anchored fkYAML node is
        // destroyed, the anchor and all its aliases become null.
        struct Found {
            const fkyaml::node &value;
            const std::string &key; // as the document spells it
            Spelling rule;          // for the keys inside the value

            Fault fault(Wanted wanted) const { return {key, Scalars::shown(value), wanted}; }
        };

        // The exact key wins; without it, the first one that is spelled differently.
        std::optional<Found> find(const fkyaml::node &mapping, std::string_view key, Spelling rule) {
            std::optional<Found> similar;
            if (!mapping.is_mapping()) return similar;
            for (const auto &[name, value] : mapping.as_map()) {
                if (!name.is_string()) continue;
                const auto &spelled = name.as_str();
                if (spelled == key) return Found{value, spelled, rule};
                if (!similar && isSameKey(spelled, key, rule)) similar.emplace(value, spelled, rule);
            }
            return similar;
        }

        const fkyaml::node *findExactly(const fkyaml::node &mapping, std::string_view key) {
            const auto found = find(mapping, key, Spelling::AnyCase);
            return found && found->key == key ? &found->value : nullptr;
        }

        // --- One value into one field ---

        void take(const Found &found, std::string &field) {
            if (auto text = Scalars::text(found.value)) field = std::move(*text);
        }

        // null keeps what the field starts with.
        void take(const Found &found, Number &field) {
            if (found.value.is_null()) return;
            const auto number = Scalars::wholeNumber(found.value);
            field = number ? Number(*number) : Number(0, {found.fault(Wanted::WholeNumber)});
        }

        void take(const Found &found, Flag &field) {
            if (found.value.is_null()) return;
            const auto flag = Scalars::trueOrFalse(found.value);
            field = flag ? Flag(*flag) : Flag(false, {found.fault(Wanted::TrueOrFalse)});
        }

        // An item of a list or a table. A list or a mapping in its place is dropped, null is not worth a report.
        std::optional<std::string> itemText(const fkyaml::node &item, const std::string &key, std::vector<Fault> &faults) {
            auto text = Scalars::text(item);
            if (!text && !item.is_null()) faults.push_back({key, Scalars::shown(item), Wanted::Text});
            return text;
        }

        // A string alone is a list of one item.
        std::vector<std::string> itemsOf(const fkyaml::node &list, const std::string &key, std::vector<Fault> &faults) {
            if (list.is_string()) return {list.as_str()};
            std::vector<std::string> items;
            if (!list.is_sequence()) return items;
            for (const auto &item : list.as_seq()) {
                if (auto text = itemText(item, key, faults)) items.push_back(std::move(*text));
            }
            return items;
        }

        void take(const Found &found, Texts &field) {
            std::vector<Fault> faults;
            auto items = itemsOf(found.value, found.key, faults);
            field = Texts(std::move(items), std::move(faults));
        }

        void take(const Found &found, TextTable &field) {
            if (!found.value.is_mapping()) return;
            std::map<std::string, std::string> table;
            std::vector<Fault> faults;
            for (const auto &[nameNode, item] : found.value.as_map()) {
                const auto name = Scalars::text(nameNode);
                if (!name) continue;
                auto text = itemText(item, found.key, faults);
                if (text || item.is_null()) table[*name] = std::move(text).value_or(std::string());
            }
            field = TextTable(std::move(table), std::move(faults));
        }

        void take(const Found &found, TextListTable &field) {
            if (!found.value.is_mapping()) return;
            std::map<std::string, std::vector<std::string>> table;
            std::vector<Fault> faults;
            for (const auto &[nameNode, item] : found.value.as_map()) {
                if (const auto name = Scalars::text(nameNode)) table[*name] = itemsOf(item, found.key, faults);
            }
            field = TextListTable(std::move(table), std::move(faults));
        }

        Reserved reservedOf(const fkyaml::node &value) {
            Reserved reserved;
            if (value.is_string()) {
                const auto &text = value.as_str();
                // Go reads padded base64 only, whose length is a multiple of four.
                const auto bytes = QByteArray::fromBase64Encoding(QByteArray::fromStdString(text), QByteArray::AbortOnBase64DecodingErrors);
                if (!bytes || text.size() % 4 != 0) reserved.text = text;
                else for (const char byte : *bytes) reserved.value.push_back(static_cast<std::uint8_t>(byte));
                return reserved;
            }
            if (!value.is_sequence()) {
                reserved.text = Scalars::shown(value);
                return reserved;
            }
            bool isAllNumbers = true;
            for (const auto &item : value.as_seq()) {
                const auto number = Scalars::wholeNumber(item);
                isAllNumbers = isAllNumbers && number;
                reserved.value.push_back(number.value_or(0));
                if (!reserved.text.empty() || reserved.value.size() > 1) reserved.text += ',';
                reserved.text += Scalars::shown(item);
            }
            if (isAllNumbers) reserved.text.clear();
            else reserved.value.clear();
            return reserved;
        }

        void take(const Found &found, std::optional<Reserved> &field) {
            field = reservedOf(found.value);
        }

        // Used by `allowed-ips` alone: whatever is not a string is no address.
        void take(const Found &found, std::vector<std::string> &field) {
            if (found.value.is_string()) field = {found.value.as_str()};
            if (!found.value.is_sequence()) return;
            for (const auto &item : found.value.as_seq()) {
                if (item.is_string()) field.push_back(item.as_str());
            }
        }

        // --- Structures ---

        template <typename S>
        struct Field {
            std::string_view key;
            void (*read)(const Found &, S &);
        };

        // Fields<S>::list names the keys of S. They are read in this order, so of two keys for one field the later one wins.
        template <typename S>
        struct Fields;

        template <typename S>
        S structure(const fkyaml::node &mapping, Spelling rule) {
            S result;
            for (const auto &field : Fields<S>::list) {
                if (const auto found = find(mapping, field.key, rule)) field.read(*found, result);
            }
            return result;
        }

        template <typename S>
        void take(const Found &found, S &field) {
            field = structure<S>(found.value, found.rule);
        }

        void take(const Found &found, std::optional<Amnezia> &field) {
            if (found.value.is_mapping()) field = structure<Amnezia>(found.value, found.rule);
        }

        void take(const Found &found, std::vector<WireguardPeer> &field) {
            if (found.value.is_null()) return;
            for (const auto &peer : found.value.as_seq()) field.push_back(structure<WireguardPeer>(peer, found.rule));
        }

        template <typename T>
        void take(const Found &found, std::optional<T> &field) {
            if (!found.value.is_null()) take(found, field.emplace());
        }

        // --- The wrappers of TLS ---

        // mihomo turns a wrapper on when one of these options is set.
        struct Wrapper {
            std::array<std::string_view, 3> texts;
            std::string_view number;
        };

        constexpr Wrapper shadowTls{{"password"}, "version"};
        constexpr Wrapper restls{{"password", "version-hint", "restls-script"}, {}};
        constexpr Wrapper jls{{"username", "password"}, {}};
        constexpr Wrapper tlsMirror{{"primary-key"}, {}};

        // Options mihomo could not read count as set too: it would refuse the entry.
        bool isTurnedOn(const Found &options, const Wrapper &wrapper) {
            if (options.value.is_null()) return false;
            if (!options.value.is_mapping()) return true;
            for (const auto key : wrapper.texts) {
                const auto found = key.empty() ? std::nullopt : find(options.value, key, options.rule);
                if (found && !found->value.is_null() && Scalars::text(found->value) != "") return true;
            }
            const auto number = wrapper.number.empty() ? std::nullopt : find(options.value, wrapper.number, options.rule);
            return number && !number->value.is_null() && Scalars::wholeNumber(number->value) != 0;
        }

        // --- The rows of the tables ---

        template <auto Member>
        struct Slot;

        template <typename S, typename T, T S::*Member>
        struct Slot<Member> {
            static void read(const Found &found, S &target) { take(found, target.*Member); }

            // An empty list replaces the default of the core, so only a real list may become one.
            static void readList(const Found &found, S &target) {
                if (found.value.is_string() || found.value.is_sequence()) take(found, target.*Member);
            }

            template <const Wrapper &Options>
            static void readWrapper(const Found &found, S &target) { target.*Member = isTurnedOn(found, Options); }
        };

        template <auto Member>
        constexpr auto into = &Slot<Member>::read;

        template <auto Member>
        constexpr auto listOnly = &Slot<Member>::readList;

        template <auto Member, const Wrapper &Options>
        constexpr auto turnedOn = &Slot<Member>::template readWrapper<Options>;

        // A member's name with '-' for '_'.
        template <std::size_t Size>
        struct DashedName {
            char text[Size]{};

            consteval DashedName(const char (&member)[Size]) {
                std::ranges::replace_copy(member, text, '_', '-');
            }
        };

        template <DashedName Name>
        constexpr std::string_view dashed{Name.text, sizeof(Name.text) - 1};

#define KEY(member) {dashed<#member>, into<&S::member>}

        template <>
        struct Fields<Ech> {
            using S = Ech;
            static constexpr Field<S> list[] = {
                KEY(enable), KEY(config), KEY(query_server_name),
            };
        };

        template <>
        struct Fields<Reality> {
            using S = Reality;
            static constexpr Field<S> list[] = {
                KEY(public_key), KEY(short_id), KEY(support_x25519mlkem768),
            };
        };

        template <>
        struct Fields<Brutal> {
            using S = Brutal;
            static constexpr Field<S> list[] = {
                KEY(enabled), KEY(up), KEY(down),
            };
        };

        template <>
        struct Fields<Smux> {
            using S = Smux;
            static constexpr Field<S> list[] = {
                KEY(enabled), KEY(padding), KEY(only_tcp), KEY(max_connections), KEY(max_streams), KEY(min_streams), KEY(protocol),
                KEY(brutal_opts),
            };
        };

        template <>
        struct Fields<WebSocket> {
            using S = WebSocket;
            static constexpr Field<S> list[] = {
                KEY(path), KEY(early_data_header_name), KEY(headers), KEY(max_early_data), KEY(v2ray_http_upgrade),
                KEY(v2ray_http_upgrade_fast_open),
            };
        };

        template <>
        struct Fields<Http> {
            using S = Http;
            static constexpr Field<S> list[] = {
                KEY(method), KEY(path), KEY(headers),
            };
        };

        template <>
        struct Fields<Http2> {
            using S = Http2;
            static constexpr Field<S> list[] = {
                KEY(path), KEY(host),
            };
        };

        template <>
        struct Fields<Grpc> {
            using S = Grpc;
            static constexpr Field<S> list[] = {
                KEY(grpc_service_name), KEY(grpc_user_agent), KEY(ping_interval),
            };
        };

        template <>
        struct Fields<XhttpReuse> {
            using S = XhttpReuse;
            static constexpr Field<S> list[] = {
                KEY(max_concurrency), KEY(max_connections), KEY(c_max_reuse_times), KEY(h_max_request_times),
                KEY(h_max_reusable_secs), KEY(h_keep_alive_period),
            };
        };

        template <>
        struct Fields<XhttpDownload> {
            using S = XhttpDownload;
            static constexpr Field<S> list[] = {
                KEY(mode), KEY(host), KEY(path), KEY(server), KEY(servername), KEY(client_fingerprint), KEY(headers), KEY(port),
                KEY(tls), KEY(skip_cert_verify), {"alpn", listOnly<&S::alpn>}, KEY(fingerprint), KEY(certificate), KEY(private_key),
                KEY(name_cert_verify), KEY(ech_opts), KEY(reality_opts),
                {"shadow-tls-opts", turnedOn<&S::has_shadow_tls_opts, shadowTls>},
                {"restls-opts", turnedOn<&S::has_restls_opts, restls>}, {"jls-opts", turnedOn<&S::has_jls_opts, jls>},
                KEY(x_padding_obfs_mode), KEY(x_padding_key), KEY(x_padding_header), KEY(x_padding_placement), KEY(x_padding_method),
                KEY(reuse_settings),
            };
        };

        // Any value but null asks for a download leg of its own.
        void readDownloadSettings(const Found &found, Xhttp &xhttp) {
            if (found.value.is_null()) return;
            xhttp.has_download_settings = true;
            take(found, xhttp.download_settings);
        }

        template <>
        struct Fields<Xhttp> {
            using S = Xhttp;
            static constexpr Field<S> list[] = {
                KEY(host), KEY(path), KEY(mode), KEY(headers), KEY(no_grpc_header), KEY(x_padding_obfs_mode), KEY(x_padding_bytes),
                KEY(x_padding_key), KEY(x_padding_header), KEY(x_padding_placement), KEY(x_padding_method), KEY(uplink_http_method),
                KEY(uplink_data_placement), KEY(uplink_data_key), KEY(uplink_chunk_size),
                {"session-id-placement", into<&S::session_placement>}, KEY(session_placement),
                {"session-id-key", into<&S::session_key>}, KEY(session_key), {"session-id-table", into<&S::session_table>},
                KEY(session_table), {"session-id-length", into<&S::session_length>}, KEY(session_length), KEY(seq_placement),
                KEY(seq_key), KEY(sc_max_each_post_bytes), KEY(sc_min_posts_interval_ms), KEY(reuse_settings),
                {"download-settings", readDownloadSettings},
            };
        };

        template <>
        struct Fields<SimpleObfs> {
            using S = SimpleObfs;
            static constexpr Field<S> list[] = {
                KEY(mode), KEY(host),
            };
        };

        template <>
        struct Fields<V2rayPlugin> {
            using S = V2rayPlugin;
            static constexpr Field<S> list[] = {
                KEY(mode), KEY(host), KEY(path), KEY(mux), KEY(headers), KEY(tls), KEY(skip_cert_verify), KEY(fingerprint),
                KEY(certificate), KEY(private_key), KEY(name_cert_verify), KEY(ech_opts), KEY(v2ray_http_upgrade),
                KEY(v2ray_http_upgrade_fast_open),
            };
        };

        template <>
        struct Fields<ShadowTlsPlugin> {
            using S = ShadowTlsPlugin;
            static constexpr Field<S> list[] = {
                KEY(host), KEY(password), KEY(version), KEY(alpn), KEY(skip_cert_verify), KEY(fingerprint), KEY(certificate),
                KEY(private_key), KEY(name_cert_verify),
            };
        };

        template <>
        struct Fields<TrojanShadowsocks> {
            using S = TrojanShadowsocks;
            static constexpr Field<S> list[] = {
                KEY(enabled), KEY(method), KEY(password),
            };
        };

        template <>
        struct Fields<Realm> {
            using S = Realm;
            static constexpr Field<S> list[] = {
                KEY(enable), KEY(skip_cert_verify), KEY(server_url), KEY(token), KEY(realm_id), KEY(sni), KEY(stun_servers),
                KEY(alpn), KEY(name_cert_verify), KEY(fingerprint), KEY(certificate), KEY(private_key),
            };
        };

        template <>
        struct Fields<WireguardPeer> {
            using S = WireguardPeer;
            static constexpr Field<S> list[] = {
                KEY(server), KEY(ip), KEY(ipv6), KEY(public_key), KEY(pre_shared_key), KEY(port), KEY(reserved), KEY(allowed_ips),
            };
        };

        template <>
        struct Fields<Amnezia> {
            using S = Amnezia;
            static constexpr Field<S> list[] = {
                KEY(version), KEY(jc), KEY(jmin), KEY(jmax), KEY(s1), KEY(s2), KEY(s3), KEY(s4), KEY(h1), KEY(h2), KEY(h3), KEY(h4),
                KEY(i1), KEY(i2), KEY(i3), KEY(i4), KEY(i5), KEY(j1), KEY(j2), KEY(j3), KEY(itime), KEY(header_protection_key),
                KEY(content_padding_addition), KEY(rekey_after_time), KEY(rekey_timeout), KEY(reject_after_time),
                KEY(keepalive_timeout), KEY(max_handshake_attempts), KEY(random_trailers), KEY(disable_cookies),
            };
        };

        void readUdp(const Found &found, Entry &entry) {
            take(found, entry.udp);
            entry.has_udp = !found.value.is_null() && !entry.udp.isFaulty();
        }

        template <>
        struct Fields<Entry> {
            using S = Entry;
            static constexpr Field<S> list[] = {
                KEY(name), KEY(type), KEY(server), KEY(port), KEY(dialer_proxy), KEY(interface_name), KEY(ip_version),
                KEY(routing_mark), KEY(tfo), KEY(mptcp), {"udp", readUdp}, KEY(udp_over_tcp), KEY(udp_over_tcp_version), KEY(smux),
                KEY(username), KEY(password), KEY(uuid), KEY(token), KEY(psk), KEY(cipher), KEY(encryption), KEY(private_key),
                KEY(private_key_passphrase), KEY(public_key), KEY(pre_shared_key), KEY(tls), KEY(skip_cert_verify), KEY(disable_sni),
                KEY(sni), KEY(servername), KEY(name_cert_verify), KEY(client_fingerprint), KEY(fingerprint), KEY(certificate),
                KEY(alpn), KEY(ech_opts), KEY(reality_opts), {"shadow-tls-opts", turnedOn<&S::has_shadow_tls_opts, shadowTls>},
                {"restls-opts", turnedOn<&S::has_restls_opts, restls>}, {"jls-opts", turnedOn<&S::has_jls_opts, jls>},
                {"tlsmirror-opts", turnedOn<&S::has_tlsmirror_opts, tlsMirror>}, KEY(network), KEY(ws_opts), KEY(ws_headers),
                KEY(http_opts), KEY(h2_opts), KEY(grpc_opts), KEY(xhttp_opts), KEY(headers), {"alterId", into<&S::alterId>},
                KEY(global_padding), KEY(authenticated_length), KEY(packet_addr), KEY(xudp), KEY(packet_encoding), KEY(flow),
                KEY(ss_opts), KEY(plugin), KEY(obfs), KEY(obfs_param), KEY(protocol), KEY(protocol_param), KEY(obfs_opts),
                KEY(version), KEY(reuse), KEY(up), KEY(down), KEY(ports), KEY(hop_interval), KEY(up_speed), KEY(down_speed),
                KEY(auth), KEY(auth_str), KEY(recv_window), KEY(recv_window_conn), KEY(obfs_protocol), KEY(obfs_password),
                KEY(obfs_min_packet_size), KEY(obfs_max_packet_size), KEY(fast_open),
                {"disable_mtu_discovery", into<&S::disable_mtu_discovery>}, KEY(congestion_controller), KEY(bbr_profile), KEY(cwnd),
                KEY(udp_mtu), KEY(handshake_timeout), KEY(realm_opts), KEY(initial_stream_receive_window),
                KEY(max_stream_receive_window), KEY(initial_connection_receive_window), KEY(max_connection_receive_window),
                KEY(udp_relay_mode), KEY(udp_over_stream), KEY(reduce_rtt), KEY(quic), KEY(health_check),
                KEY(udp_over_stream_version), KEY(heartbeat_interval), KEY(request_timeout), KEY(max_udp_relay_packet_size),
                KEY(max_open_streams), KEY(idle_session_check_interval), KEY(idle_session_timeout), KEY(min_idle_session),
                KEY(port_range), KEY(transport), KEY(multiplexing), KEY(traffic_pattern), KEY(handshake_mode), KEY(mode), KEY(uri),
                KEY(client_metadata), KEY(host_key), KEY(host_key_algorithms), KEY(ip), KEY(ipv6), KEY(reserved), KEY(peers),
                KEY(persistent_keepalive), KEY(keepalive), KEY(workers), KEY(mtu), KEY(amnezia_wg_option), KEY(wnoise),
                KEY(wnoisecount), KEY(wpayloadsize), KEY(proto), KEY(dev), KEY(comp_lzo), KEY(data_ciphers_fallback),
                KEY(data_ciphers), KEY(ca), KEY(cert), KEY(key), KEY(tls_auth), KEY(key_direction), KEY(tls_crypt), KEY(tls_crypt_v2),
                KEY(ping), KEY(ping_restart), KEY(hostname), KEY(auth_key), KEY(control_url), KEY(exit_node), KEY(ephemeral),
                KEY(accept_routes), KEY(exit_node_allow_lan_access),
            };
        };

#undef KEY

        // --- What does not fit a table ---

        void readPluginOptions(const fkyaml::node &mapping, Entry &entry) {
            const auto options = find(mapping, "plugin-opts", Spelling::AnyCaseAndDash);
            if (entry.type != "ss" || !options) return;
            if (entry.plugin == "v2ray-plugin") {
                entry.plugin_opts = structure<V2rayPlugin>(options->value, Spelling::AnyCase);
            } else if (entry.plugin == "obfs") {
                const auto simple = structure<SimpleObfs>(options->value, Spelling::AnyCase);
                entry.plugin_opts.mode = simple.mode;
                entry.plugin_opts.host = simple.host;
            } else if (entry.plugin == "shadow-tls") {
                entry.shadow_tls_plugin = structure<ShadowTlsPlugin>(options->value, Spelling::AnyCase);
            }
        }

        // The spelling with '_'. When the field without it was read from the same key, both share the value and its fault.
        template <typename T>
        void readUnderscored(const fkyaml::node &mapping, const std::string &key, const T &dashedField, T &field) {
            const auto *value = findExactly(mapping, key);
            if (!value) return;
            auto dashedKey = key;
            std::ranges::replace(dashedKey, '_', '-');
            const auto dashedValue = find(mapping, dashedKey, Spelling::AnyCaseAndDash);
            if (&dashedValue->value == value) field = dashedField;
            else take(Found{*value, key, Spelling::AnyCaseAndDash}, field);
        }
    } // namespace

    Entry ReadEntry(const fkyaml::node &mapping) {
        auto entry = structure<Entry>(mapping, Spelling::AnyCaseAndDash);
        readPluginOptions(mapping, entry);
        readUnderscored(mapping, "auth_str", entry.auth_str, entry.auth_str1);
        readUnderscored(mapping, "recv_window", entry.recv_window, entry.recv_window1);
        readUnderscored(mapping, "recv_window_conn", entry.recv_window_conn, entry.recv_window_conn1);
        return entry;
    }

    std::string ReadEntryName(const fkyaml::node &entry) {
        const auto name = find(entry, "name", Spelling::AnyCaseAndDash);
        return name ? Scalars::text(name->value).value_or(std::string()) : std::string();
    }

    std::vector<Provider> ReadProviders(const fkyaml::node &providers) {
        std::vector<Provider> list;
        if (!providers.is_mapping()) return list;
        for (const auto &[name, options] : providers.as_map()) {
            auto &provider = list.emplace_back();
            provider.name = Scalars::text(name).value_or(std::string());
            if (const auto type = find(options, "type", Spelling::AnyCase)) take(*type, provider.type);
            if (const auto url = find(options, "url", Spelling::AnyCase)) take(*url, provider.url);
        }
        return list;
    }
} // namespace clash
