# FenOsa · 2026-12-23 · GPL-3.0
"""Do two builds read the same subscriptions the same way and write the same configurations for the cores?

  python compare_configs.py <old FenOsa executable> <new FenOsa executable> [--keep <folder for the results>]

Both import the same made-up subscriptions of every kind. Then both write the configurations of all servers from one copy of
the same data (-dump-configs), again and again with other settings. Nothing is connected; no core starts for the writing.
"""
import base64, concurrent.futures, difflib, json, os, re, shutil, sqlite3, subprocess, sys, tempfile, time, uuid
from urllib.parse import quote

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import App, Fixtures, change_settings, remove  # noqa: E402

U = "11111111-2222-3333-4444-555555555555"
KEY = "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8="  # 32 bytes, base64
PBK = "jNXHt1yRo0vDuchQlIP6Z0ZvjT3KtzVI-T4E7RoLJS0"
B64 = lambda text: base64.b64encode(text.encode()).decode()
VMESS = lambda **v: "vmess://" + B64(json.dumps({"v": "2", "add": "vm.example.org", "port": "443", "id": U, "aid": "0", **v}))

LINKS = [
    f"vless://{U}@a.example.org:443?type=tcp&security=reality&pbk={PBK}&fp=chrome&sni=www.example.org&sid=6ba85179e30d4fc2&flow=xtls-rprx-vision#Reality",
    f"vless://{U}@a.example.org:443?type=ws&security=tls&path=%2Fws%3Fed%3D2048&host=ws.example.org&sni=ws.example.org&alpn=h2%2Chttp%2F1.1&fp=firefox#Ws",
    f"vless://{U}@a.example.org:8443?type=grpc&serviceName=svc&security=tls&sni=g.example.org&allowInsecure=1#Grpc",
    f"vless://{U}@a.example.org:80?type=http&path=%2Fh&host=h.example.org#Http",
    f"vless://{U}@a.example.org:443?type=httpupgrade&path=%2Fup&host=u.example.org&security=tls#Upgrade",
    f"vless://{U}@a.example.org:443?type=xhttp&path=%2Fx&mode=auto&host=x.example.org&security=tls&sni=x.example.org&extra=" + quote('{"xPaddingBytes":"100-1000","noGRPCHeader":true}') + "#Xhttp",
    f"vless://{U}@a.example.org:443?type=xhttp&path=%2Fx&security=reality&pbk={PBK}&fp=chrome&sni=www.example.org&sid=aa&spx=%2F#XhttpReality",
    f"vless://{U}@a.example.org:4443?type=kcp&seed=abc&headerType=wechat-video#Kcp",
    f"vless://{U}@[2001:db8::1]:443?security=none&packetEncoding=xudp#Six",
    f"vless://{U}@a.example.org:443?encryption=mlkem768x25519plus.native.0rtt.{PBK}&security=none&type=tcp#Pq",
    VMESS(ps="VmWs", net="ws", path="/v", host="v.example.org", tls="tls", sni="v.example.org", scy="auto", fp="chrome"),
    VMESS(ps="VmTcpHttp", net="tcp", type="http", path="/a,/b", host="v.example.org", tls=""),
    VMESS(ps="VmGrpc", net="grpc", path="svc", tls="tls", alpn="h2", scy="chacha20-poly1305"),
    VMESS(ps="VmH2", net="h2", path="/h2", host="v.example.org", tls="tls", scy="none"),
    f"vmess://{U}@vm.example.org:443?type=ws&path=%2Fz&security=tls&encryption=auto#VmStd",
    "trojan://secret%40word@t.example.org:443?sni=t.example.org&alpn=h2#Trojan",
    "trojan://secret@t.example.org:443?type=ws&path=%2Ft&host=t.example.org&allowInsecure=1&fp=safari#TrojanWs",
    "trojan://secret@t.example.org:443?type=grpc&serviceName=tg&security=tls#TrojanGrpc",
    "ss://" + B64("aes-256-gcm:pass word") + "@s.example.org:8388#Ss",
    "ss://" + B64("chacha20-ietf-poly1305:pw@s.example.org:8388") + "#SsOld",
    f"ss://2022-blake3-aes-256-gcm:{quote(KEY, safe='')}@s.example.org:8388#Ss2022",
    "ss://" + B64("aes-128-gcm:pw") + "@s.example.org:8388/?plugin=" + quote("obfs-local;obfs=http;obfs-host=o.example.org") + "#SsObfs",
    "ss://" + B64("aes-128-gcm:pw") + "@s.example.org:8388/?plugin=" + quote("v2ray-plugin;tls;host=o.example.org;path=/p") + "#SsV2ray",
    "socks5://user:pa%3Ass@k.example.org:1080#Socks",
    "socks4://k.example.org:1080#Socks4",
    "socks://" + B64("user:pw") + "@k.example.org:1080#SocksB64",
    "http://user:pw@h.example.org:8080#HttpProxy",
    "https://user:pw@h.example.org:443#HttpsProxy",
    "hysteria://hy.example.org:443?protocol=udp&auth=pw&peer=hy.example.org&insecure=1&upmbps=100&downmbps=200&alpn=h3&obfs=xplus&obfsParam=ob#Hy1",
    "hysteria2://pw@hy.example.org:443?sni=hy.example.org&obfs=salamander&obfs-password=ob&insecure=1#Hy2",
    "hy2://user:pw@hy.example.org:443,5000-6000?sni=hy.example.org&pinSHA256=" + "ab" * 32 + "#Hy2Ports",
    f"tuic://{U}:pw@tu.example.org:443?congestion_control=bbr&udp_relay_mode=native&alpn=h3&sni=tu.example.org&allow_insecure=1#Tuic",
    "naive+https://user:pw@n.example.org:443?padding=1#Naive",
    "naive+quic://user:pw@n.example.org:443#NaiveQuic",
    "anytls://pw@an.example.org:443?sni=an.example.org&insecure=1&fp=chrome#AnyTls",
    "mierus://user:pw@mi.example.org?port=6666&protocol=TCP&port=7000-7010&protocol=UDP&multiplexing=MULTIPLEXING_HIGH&profile=Mieru",
    "snell://psk@sn.example.org:4400?version=4&obfs=http&obfs-host=o.example.org#Snell",
    "shadowtls://pw@st.example.org:443?version=3&sni=st.example.org#ShadowTls",
    f"wg://{quote(KEY, safe='')}@wg.example.org:51820?publickey={quote(KEY, safe='')}&address=10.0.0.2%2F32&mtu=1280&reserved=1%2C2%2C3&presharedkey={quote(KEY, safe='')}#Wg",
    f"awg://{quote(KEY, safe='')}@wg.example.org:51820?publickey={quote(KEY, safe='')}&address=10.0.0.2%2F32%2Cfd00%3A%3A2%2F128&jc=4&jmin=40&jmax=70&s1=10&s2=20&h1=1&h2=2&h3=3&h4=4#Awg",
    "ssh://user:pw@sh.example.org:22#Ssh",
    "tt://user:pw@tr.example.org:443?sni=tr.example.org#Trust",
    "vless://broken", "what is this",
]

CLASH = f"""
proxies:
  - {{name: "C vless", type: vless, server: c.example.org, port: 443, uuid: {U}, network: ws, tls: true, servername: c.example.org, client-fingerprint: chrome, ws-opts: {{path: /c, headers: {{Host: c.example.org}}}}}}
  - {{name: "C reality", type: vless, server: c.example.org, port: 443, uuid: {U}, network: tcp, tls: true, udp: true, flow: xtls-rprx-vision, servername: www.example.org, reality-opts: {{public-key: {PBK}, short-id: "aabb"}}, client-fingerprint: chrome}}
  - {{name: "C vmess", type: vmess, server: c.example.org, port: 443, uuid: {U}, alterId: 0, cipher: auto, tls: true, network: grpc, grpc-opts: {{grpc-service-name: g}}, smux: {{enabled: true, protocol: h2mux, max-streams: 8}}}}
  - {{name: "C trojan", type: trojan, server: c.example.org, port: 443, password: pw, sni: c.example.org, skip-cert-verify: true, alpn: [h2, http/1.1]}}
  - {{name: "C ss", type: ss, server: c.example.org, port: 8388, cipher: aes-256-gcm, password: pw, plugin: obfs, plugin-opts: {{mode: tls, host: o.example.org}}}}
  - {{name: "C ss tls", type: ss, server: c.example.org, port: 8388, cipher: 2022-blake3-aes-256-gcm, password: "{KEY}", plugin: shadow-tls, plugin-opts: {{host: o.example.org, password: pw, version: 3}}}}
  - {{name: "C socks", type: socks5, server: c.example.org, port: 1080, username: u, password: p, tls: false}}
  - {{name: "C http", type: http, server: c.example.org, port: 8080, username: u, password: p, tls: true, sni: c.example.org}}
  - {{name: "C hy2", type: hysteria2, server: c.example.org, port: 443, ports: 1000-2000, password: pw, up: "30 Mbps", down: "200 Mbps", obfs: salamander, obfs-password: ob, sni: c.example.org}}
  - {{name: "C hy", type: hysteria, server: c.example.org, port: 443, auth-str: pw, up: "30 Mbps", down: "200 Mbps", alpn: [h3], sni: c.example.org}}
  - {{name: "C tuic", type: tuic, server: c.example.org, port: 443, uuid: {U}, password: pw, congestion-controller: bbr, udp-relay-mode: native, reduce-rtt: true, alpn: [h3]}}
  - {{name: "C anytls", type: anytls, server: c.example.org, port: 443, password: pw, sni: c.example.org, client-fingerprint: chrome}}
  - {{name: "C snell", type: snell, server: c.example.org, port: 4400, psk: pw, version: 4}}
  - {{name: "C mieru", type: mieru, server: c.example.org, port-range: 2090-2099, transport: TCP, username: u, password: p}}
  - {{name: "C ssh", type: ssh, server: c.example.org, port: 22, username: u, password: p}}
  - {{name: "C wg", type: wireguard, server: c.example.org, port: 51820, ip: 10.0.0.2, ipv6: "fd00::2", private-key: "{KEY}", public-key: "{KEY}", reserved: [1, 2, 3], mtu: 1408}}
  - {{name: "C masque", type: masque, server: c.example.org, port: 443, private-key: "{KEY}", public-key: "{KEY}", ip: 10.0.0.2/32, sni: c.example.org}}
proxy-groups:
  - {{name: auto, type: url-test, proxies: ["C vless"], url: "http://127.0.0.1/", interval: 300}}
rules:
  - DOMAIN-SUFFIX,direct.example.org,DIRECT
  - MATCH,auto
"""

TLS = {"enabled": True, "server_name": "b.example.org", "utls": {"enabled": True, "fingerprint": "chrome"}}
B = lambda kind, **v: {"type": kind, "tag": f"B {kind}{len(json.dumps(v)) % 97}", "server": "b.example.org", "server_port": 443, **v}
SINGBOX = {"outbounds": [
    B("vless", uuid=U, flow="xtls-rprx-vision", tls={**TLS, "reality": {"enabled": True, "public_key": PBK, "short_id": "ab"}}),
    B("vless", uuid=U, tls=TLS, transport={"type": "ws", "path": "/b", "headers": {"Host": "b.example.org"}, "max_early_data": 2048, "early_data_header_name": "Sec-WebSocket-Protocol"}),
    B("vmess", uuid=U, security="auto", alter_id=0, tls=TLS, transport={"type": "grpc", "service_name": "s"}, multiplex={"enabled": True, "protocol": "smux", "max_connections": 4, "padding": True}),
    B("trojan", password="pw", tls={**TLS, "alpn": ["h2"], "ech": {"enabled": True, "config": ["-----BEGIN ECH CONFIGS-----", KEY, "-----END ECH CONFIGS-----"]}}),
    B("shadowsocks", method="2022-blake3-aes-128-gcm", password="AAECAwQFBgcICQoLDA0ODw==", udp_over_tcp={"enabled": True, "version": 2}),
    B("socks", version="5", username="u", password="p"),
    B("http", username="u", password="p", tls=TLS, path="/p", headers={"X-A": ["1"]}),
    B("hysteria2", password="pw", up_mbps=10, down_mbps=20, obfs={"type": "salamander", "password": "ob"}, tls={"enabled": True, "server_name": "b.example.org", "insecure": True}, server_ports=["2080:3000"], hop_interval="30s"),
    B("hysteria", auth_str="pw", up_mbps=10, down_mbps=20, obfs="ob", tls={"enabled": True, "alpn": ["h3"]}),
    B("tuic", uuid=U, password="pw", congestion_control="bbr", zero_rtt_handshake=True, heartbeat="10s", tls={"enabled": True, "alpn": ["h3"]}),
    B("anytls", password="pw", idle_session_timeout="30s", tls=TLS),
    B("naive", username="u", password="p", tls={"enabled": True, "server_name": "b.example.org"}),
    B("shadowtls", version=3, password="pw", tls=TLS),
    B("ssh", user="u", password="p", host_key=["ssh-ed25519 AAAA"]),
    B("trusttunnel", username="u", password="p", tls=TLS),
    B("snell", psk="pw", version=4),
    B("mieru", username="u", password="p", transport="TCP"),
    {"type": "selector", "tag": "select", "outbounds": ["B x"]},
    {"type": "direct", "tag": "direct"},
], "endpoints": [
    {"type": "wireguard", "tag": "B wg", "address": ["10.0.0.2/32", "fd00::2/128"], "private_key": KEY, "mtu": 1300,
     "peers": [{"address": "b.example.org", "port": 51820, "public_key": KEY, "pre_shared_key": KEY, "allowed_ips": ["0.0.0.0/0", "::/0"], "persistent_keepalive_interval": 25, "reserved": [1, 2, 3]}]},
    {"type": "tailscale", "tag": "B ts", "auth_key": "tskey-none", "hostname": "fixture"},
], "route": {"rules": [{"domain_suffix": ["direct.example.org"], "outbound": "direct"}, {"ip_is_private": True, "outbound": "direct"}]}}


def xray(name, outbound, **rules):
    return {"remarks": name, "dns": {"servers": ["1.1.1.1", {"address": "8.8.8.8", "domains": ["domain:dns.example.org"]}]},
            "inbounds": [{"tag": "socks", "port": 10808, "protocol": "socks", "listen": "127.0.0.1"}],
            "outbounds": [{"tag": "proxy", **outbound}, {"tag": "direct", "protocol": "freedom"}, {"tag": "block", "protocol": "blackhole"}],
            "routing": {"domainStrategy": "IPIfNonMatch", "rules": [
                {"type": "field", "outboundTag": tag, **({"ip": values} if all(v[0].isdigit() or v.startswith("geoip") for v in values) else {"domain": values})}
                for tag, values in rules.items()]}}


NEXT = lambda extra=None: {"vnext": [{"address": "x.example.org", "port": 443, "users": [{"id": U, "encryption": "none", **(extra or {})}]}]}
XRAY = [
    xray("X vless", {"protocol": "vless", "settings": NEXT({"flow": "xtls-rprx-vision"}), "streamSettings": {"network": "tcp", "security": "reality", "realitySettings": {"publicKey": PBK, "serverName": "www.example.org", "fingerprint": "chrome", "shortId": "ab"}}},
         direct=["domain:direct.example.org", "geosite:category-ru"], block=["domain:block.example.org"]),
    xray("X xhttp", {"protocol": "vless", "settings": NEXT(), "streamSettings": {"network": "xhttp", "security": "tls", "xhttpSettings": {"path": "/x", "mode": "packet-up", "extra": {"scMaxEachPostBytes": "1000000"}}, "tlsSettings": {"serverName": "x.example.org", "alpn": ["h2"]}}},
         direct=["10.0.0.0/8", "geoip:ru"]),
    xray("X vmess", {"protocol": "vmess", "settings": NEXT({"security": "auto"}), "streamSettings": {"network": "ws", "security": "tls", "wsSettings": {"path": "/v", "headers": {"Host": "x.example.org"}}}, "mux": {"enabled": True, "concurrency": 8}}, proxy=["full:only.example.org"]),
    xray("X trojan", {"protocol": "trojan", "settings": {"servers": [{"address": "x.example.org", "port": 443, "password": "pw"}]}, "streamSettings": {"network": "grpc", "security": "tls", "grpcSettings": {"serviceName": "s"}}}),
    xray("X ss", {"protocol": "shadowsocks", "settings": {"servers": [{"address": "x.example.org", "port": 8388, "method": "aes-256-gcm", "password": "pw"}]}}),
    {**xray("X two", {"protocol": "vless", "settings": NEXT(), "streamSettings": {"network": "tcp"}}),
     "observatory": {"subjectSelector": ["proxy"], "probeURL": "http://127.0.0.1/", "probeInterval": "5m"}},
]
SUBSCRIPTIONS = {"links": LINKS, "clash": [CLASH], "singbox": [json.dumps(SINGBOX)], "xray": XRAY,
                 "packed": [B64("\n".join(LINKS[:4]))]}

# Each one on top of the fixture's own settings. Every dump holds the Tun variant of each server too.
SETTINGS = {
    "as made": {},
    "tun": {"vpn_strict_route": "true", "vpn_ipv6": "true", "enable_tun_routing": "true", "vpn_mtu": 1400, "vpn_l3_bridge": "true"},
    "adblock": {"adblock_enable": "true", "ruleset_mirror": 1},
    "fake dns": {"fakedns": "true", "enable_dns_routing": "true", "dns_predefined_enable": "true",
                 "dns_predefined_rules": '["a.example.org 10.1.1.1"]', "remote_dns": "https://dns.example.org/dns-query", "direct_dns": "tls://9.9.9.9"},
    "xray for vless": {"xray_vless_preference": 2, "xray_mux_default_on": "true"},
    "xray for xhttp only": {"xray_vless_preference": 0},
    "mux and fragments": {"mux_default_on": "true", "mux_protocol": "h2mux", "fragment_default_on": "true", "tls_tricks_default_on": "true"},
    "strategies": {"domain_strategy": "ipv4_only", "outbound_domain_strategy": "prefer_ipv6", "enable_ntp": "true", "disable_private_range_bypass": "true",
                   "dns_final_out": "direct", "dns_disable_cache": "true"},
    "login": {"inbound_auth": "true", "inbound_user": "u", "inbound_pass": "p", "enable_stats": "false", "log_level": "debug", "core_box_clash_api": 9090},
}

# What a rewrite changed on purpose: (text of the old build, text of the new one).
RENAMED = [("throne-", "fenosa-")]
# Lines only one of them writes: the empty set of rules in place of one not downloaded yet; the web page of the Clash API, which is gone.
ONLY_ONE_HAS = ('"initial_path": "<app>/rule-sets/empty.srs"', '"external_ui": "dashboard"')
# The name of the routing set that came with a subscription: the window is always Russian now.
NAMED = (re.compile(r'"name": "(.*) routing"'), r'"name": "\1 — маршрутизация"')


def database(folder):
    return next(os.path.join(d, "fenosa.db") for d, _, files in os.walk(folder) if "fenosa.db" in files)


def imported(exe):
    """A data folder in which `exe` imported all the subscriptions."""
    fixtures = Fixtures()
    for name, links in SUBSCRIPTIONS.items():
        fixtures.subscriptions[name] = (links, {"profile-title": "base64:" + B64(name)})
    app = App(exe)
    app.wait(a11y="Вставьте ссылку на подписку")
    time.sleep(1)
    app.kill()
    change_settings(app.data, fenosa_mode=2, system_proxy_enabled="false", fenosa_https_only="false", adblock_enable="false", sub_auto_update="-5",
                    test_url=fixtures.url("/generate_204"))
    app = App(exe, app.data)
    count = lambda: app.database().execute("SELECT COUNT(*) FROM profiles").fetchone()[0]
    try:
        app.wait(30, cls="Fenosa::NavButton", text="Настройки")
        for name in SUBSCRIPTIONS:
            before = count()
            if app.find(a11y="Вставьте ссылку на подписку"):
                app.type("x", a11y="Вставьте ссылку на подписку")
                app.click(cls="Fenosa::PillButton", text="Вручную")
            else:
                app.click(cls="Fenosa::SubscriptionButton")
                app.menu("Добавить подписку")
            app.type(fixtures.url("/sub/" + name), cls="QLineEdit", a11y="Ссылка или ключ от провайдера")
            app.click(cls="QPushButton", name="primary")
            app.until(lambda: count() > before, 30, f"servers of {name}")
        time.sleep(1.5)  # the last writes
    finally:
        app.kill()
    return app.data


def rows(folder):
    db = sqlite3.connect(database(folder))
    result = {}
    for table, columns in (("profiles", "id, gid, type, name, outbound_json, endpoint_json"),
                           ("groups", "id, name, profiles_json, sort_method, route_id"), ("route_profiles", "*"), ("route_rules", "*")):
        cursor = db.execute(f"SELECT {columns} FROM {table} ORDER BY 1")
        names = [c[0] for c in cursor.description]
        result[table] = [{n: v for n, v in zip(names, row) if n not in ("created_at", "updated_at")} for row in cursor]
    db.close()
    return result


def dumped(exe, folder, settings, target):
    """name of a file -> its text"""
    copy = tempfile.mkdtemp(prefix="fenosa-test-")
    shutil.copytree(folder, copy, dirs_exist_ok=True)
    change_settings(copy, **settings)
    try:
        run = subprocess.run([exe, "-dump-configs", target, "-appdata", copy], capture_output=True, stdin=subprocess.DEVNULL, timeout=300)
        if run.returncode:
            raise RuntimeError(f"{exe} ended with {run.returncode}: {run.stderr.decode(errors='replace')[-500:]}")
    finally:
        remove(copy)
    result = {}
    for name in sorted(os.listdir(target)):
        with open(os.path.join(target, name), encoding="utf-8") as file:
            text = file.read().replace(copy.replace("\\", "/"), "<data>").replace(copy.replace("\\", "\\\\"), "<data>")
        for before, now in RENAMED:
            text = text.replace(before, now)
        result[name] = "\n".join(line for line in text.splitlines() if not any(part in line for part in ONLY_ONE_HAS))
    return result


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    arguments = sys.argv[1:]
    keep = None
    if "--keep" in arguments:
        at = arguments.index("--keep")
        keep = arguments[at + 1]
        del arguments[at:at + 2]
    old, new = arguments
    work = keep or tempfile.mkdtemp(prefix="fenosa-test-")
    differences = 0

    def differ(what, a, b):
        nonlocal differences
        differences += 1
        print(f"DIFFERENT {what}")
        for line in list(difflib.unified_diff(a.splitlines(), b.splitlines(), "old", "new", lineterm="", n=1))[:14]:
            print("   " + (line if len(line) < 220 else line[:100] + " … " + line[-700:]))

    with concurrent.futures.ThreadPoolExecutor(6) as pool:
        folders = list(pool.map(imported, (old, new)))
        first, second = map(rows, folders)
        kinds = {}
        for row in first["profiles"]:
            kinds[row["type"]] = kinds.get(row["type"], 0) + 1
        print(f"imported: {len(first['profiles'])} servers, {kinds}")
        for table in first:
            text = lambda part: "\n".join(NAMED[0].sub(NAMED[1], json.dumps(row, ensure_ascii=False, sort_keys=True)) for row in part[table])
            if text(first) != text(second):
                differ(f"table {table} after the import", text(first), text(second))

        jobs = {}
        for name, settings in SETTINGS.items():
            for side, exe in (("old", old), ("new", new)):
                target = os.path.join(work, name.replace(" ", "-"), side)
                shutil.rmtree(target, ignore_errors=True)
                os.makedirs(target)
                jobs[name, side] = pool.submit(dumped, exe, folders[0], settings, target)
        for name in SETTINGS:
            a, b = jobs[name, "old"].result(), jobs[name, "new"].result()
            failed = sum('"error"' in a[f] for f in a if f != "manifest.json")
            wrong = [f for f in sorted({*a, *b}) if a.get(f) != b.get(f)]
            print(f"{name}: {len(a)} files, {failed} of them say why there is no configuration, {len(wrong)} differ")
            for file in wrong[:3]:
                differ(f"{name}: {file}", a.get(file, ""), b.get(file, ""))
            differences += max(0, len(wrong) - 3)
    for folder in folders + ([] if keep else [work]):
        remove(folder)
    print("the same" if not differences else f"{differences} differences")
    return bool(differences)


if __name__ == "__main__":
    sys.exit(main())
