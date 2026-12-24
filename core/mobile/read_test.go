// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import (
	"encoding/base64"
	"encoding/json"
	"strings"
	"testing"
)

const id = "11111111-2222-3333-4444-555555555555"
const realityKey = "jNXHt1yRo0vDuchQlIP6Z0ZvjT3KtzVI-T4E7RoLJS0"
const wireKey = "yAnz5TF%2BlXXJte14tji3zlMNq%2Bhd2rYUIgJBgB3fBmk%3D"

func pack(value any) string { return base64.StdEncoding.EncodeToString(mustJSON(value)) }

// Every link must become something that the core accepts, not merely something that looks right.
func TestLinks(t *testing.T) {
	ws := object{"v": "2", "ps": "Имя ws", "add": "a.example.com", "port": "443", "id": id, "aid": 0, "net": "ws", "host": "h.example.com", "path": "/p?ed=2048", "tls": "tls"}
	for _, c := range []struct {
		link, name, kind string
		xray             bool
	}{
		{"vless://" + id + "@a.example.com:443?type=tcp&security=reality&pbk=" + realityKey + "&fp=chrome&sni=b.com&sid=ab&flow=xtls-rprx-vision#%F0%9F%87%A9%F0%9F%87%AA%20Берлин", "🇩🇪 Берлин", "VLESS", false},
		{"vless://" + id + "@a.example.com:443?type=ws&security=tls&path=%2Fx&host=h.com#a", "a", "VLESS", false},
		{"vless://" + id + "@a.example.com:443?type=grpc&security=tls&serviceName=s#a", "a", "VLESS", false},
		{"vless://" + id + "@a.example.com:443?type=httpupgrade&security=tls&path=%2Fx#a", "a", "VLESS", false},
		{"vless://" + id + "@a.example.com:443?type=xhttp&security=reality&pbk=" + realityKey + "&sni=b.com&path=%2Fx&mode=auto#a", "a", "VLESS", true},
		{"vless://" + id + "@[2001:db8::1]:443?type=kcp&security=none#v6", "v6", "VLESS", true},
		{"vmess://" + pack(ws), "Имя ws", "VMess", false},
		{"trojan://p%40ss@a.example.com:443?sni=b.com&type=tcp#t", "t", "Trojan", false},
		{"ss://" + base64.RawURLEncoding.EncodeToString([]byte("aes-256-gcm:secret")) + "@a.example.com:8388#s", "s", "Shadowsocks", false},
		{"ss://" + base64.StdEncoding.EncodeToString([]byte("chacha20-ietf-poly1305:secret@a.example.com:8388")) + "#s2", "s2", "Shadowsocks", false},
		{"hysteria2://pw@a.example.com:443?sni=b.com&insecure=1&obfs=salamander&obfs-password=x#h", "h", "Hysteria2", false},
		{"hy2://pw@a.example.com:443,5000-6000?sni=b.com#hop", "hop", "Hysteria2", false},
		{"tuic://" + id + ":pw@a.example.com:443?congestion_control=bbr&alpn=h3&sni=b.com#u", "u", "TUIC", false},
		{"anytls://pw@a.example.com:443?sni=b.com#y", "y", "AnyTLS", false},
		{"socks5://user:pw@a.example.com:1080#k", "k", "SOCKS", false},
		{"wireguard://" + wireKey + "@a.example.com:51820?publickey=" + wireKey + "&address=10.0.0.2%2F32&reserved=1,2,3&mtu=1280#w", "w", "WireGuard", false},
	} {
		d := readDocument([]byte(c.link))
		if len(d.Servers) != 1 {
			t.Errorf("%s: %s", c.link, d.Problem)
			continue
		}
		s := d.Servers[0]
		if s.Name != c.name || s.Type != c.kind || (len(s.Xray) > 0) != c.xray {
			t.Errorf("%s: got %q %s, xray %v", c.link, s.Name, s.Type, len(s.Xray) > 0)
		}
		if s.Port == 0 || !strings.Contains(s.Address, "example.com") && s.Address != "2001:db8::1" {
			t.Errorf("%s: address %s:%d", c.link, s.Address, s.Port)
		}
		if problem := checkServer(s); problem != "" {
			t.Errorf("%s: the core refuses it: %s", c.link, problem)
		}
	}
}

func TestBadLinksAreSkipped(t *testing.T) {
	for _, link := range []string{
		"vless://@a.example.com:443", "vless://" + id + "@a.example.com:0", "vless://" + id + "@a.example.com:99999", "ss://@@@", "foo://bar",
		"vmess://not-base64!", "vless://" + id + "@0.0.0.0:1?type=tcp#Приложение%20не%20поддерживается", "https://example.com/sub",
	} {
		if d := readDocument([]byte(link)); len(d.Servers) != 0 || d.Skipped != 1 || d.Problem == "" {
			t.Errorf("%s: %d servers, %d skipped, %q", link, len(d.Servers), d.Skipped, d.Problem)
		}
	}
}

func TestDocuments(t *testing.T) {
	trojan := "trojan://pw@a.example.com:443?sni=b.com#"
	happ := "happ://routing/onadd/" + pack(object{"Name": "x", "GlobalProxy": "true", "DirectSites": []string{"geosite:ru"}})
	lines := "#profile-title: Имя\n" + happ + "\n" + trojan + "1\n\n// comment\r\n" + trojan + "2\r\n"
	clash := `
port: 7890
proxies:
  - {name: "Клэш 1", type: vless, server: a.example.com, port: 443, uuid: ` + id + `, network: ws, tls: true, servername: b.com, ws-opts: {path: /x, headers: {Host: h.com}}}
  - {name: r, type: vless, server: a.example.com, port: 443, uuid: ` + id + `, tls: true, flow: xtls-rprx-vision, client-fingerprint: chrome, reality-opts: {public-key: ` + realityKey + `, short-id: ab}}
  - {name: s, type: ss, server: a.example.com, port: 8388, cipher: aes-128-gcm, password: pw}
  - {name: h, type: hysteria2, server: a.example.com, port: 443, password: pw, sni: b.com}
  - {name: t, type: trojan, server: a.example.com, port: 443, password: pw}
  - {name: z, type: unknown, server: a.example.com, port: 443}
rules: []
`
	sing := object{"outbounds": []any{
		object{"type": "selector", "tag": "select", "outbounds": []string{"A"}}, object{"type": "direct", "tag": "direct"},
		object{"type": "trojan", "tag": "A", "server": "a.example.com", "server_port": 443, "password": "p", "tls": object{"enabled": true}},
		object{"type": "wireguard", "tag": "B", "server": "a.example.com", "server_port": 51820, "local_address": []string{"10.0.0.2/32"},
			"private_key": "yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk=", "peer_public_key": "yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk="},
	}}
	wire := "[Interface]\nPrivateKey = yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk=\nAddress = 10.0.0.2/32, fd00::2/128\nDNS = 1.1.1.1\n\n" +
		"[Peer]\nPublicKey = yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk=\nAllowedIPs = 0.0.0.0/0\nEndpoint = a.example.com:51820\nPersistentKeepalive = 25\n"
	for _, c := range []struct {
		name, text string
		want       []string
		skipped    int
	}{
		{"lines", lines, []string{"1", "2"}, 0},
		{"base64", base64.StdEncoding.EncodeToString([]byte(lines)), []string{"1", "2"}, 0},
		{"clash", clash, []string{"Клэш 1", "r", "s", "h", "t"}, 1},
		{"sing-box", string(mustJSON(sing)), []string{"A", "B"}, 0},
		{"wireguard", wire, []string{"WireGuard a.example.com"}, 0},
		{"sip008", `{"version":1,"servers":[{"remarks":"q","server":"a.example.com","server_port":8388,"password":"p","method":"aes-256-gcm"}]}`, []string{"q"}, 0},
		{"rubbish", "hello", nil, 0},
		{"empty", "", nil, 0},
	} {
		d := readDocument([]byte(c.text))
		var names []string
		for _, s := range d.Servers {
			names = append(names, s.Name)
			if problem := checkServer(s); problem != "" {
				t.Errorf("%s, %s: the core refuses it: %s", c.name, s.Name, problem)
			}
		}
		if strings.Join(names, "|") != strings.Join(c.want, "|") || d.Skipped != c.skipped {
			t.Errorf("%s: %q, skipped %d (%s)", c.name, names, d.Skipped, d.Problem)
		}
	}
	if d := readDocument([]byte(lines)); d.Routing == nil || len(d.Routing.Rules) != 1 || d.Routing.Rules[0].To != toDirect {
		t.Errorf("the rules between the links: %+v", d.Routing)
	}
}

func xrayServer(port int, name string, rules ...any) object {
	return object{"remarks": name, "outbounds": []any{
		object{"tag": "direct", "protocol": "freedom"}, object{"tag": "block", "protocol": "blackhole"},
		object{"tag": "proxy", "protocol": "socks", "settings": object{"servers": []any{object{"address": "127.0.0.1", "port": port}}}},
	}, "routing": object{"rules": rules}}
}

func TestXrayConfigurations(t *testing.T) {
	text := mustJSON([]any{xrayServer(1080, "Полный",
		object{"type": "field", "outboundTag": "direct", "domain": []string{"domain:ru", "geosite:yandex", "full:a.b", "regexp:^x"}},
		object{"type": "field", "outboundTag": "direct", "ip": []string{"geoip:private", "10.0.0.0/8", "geoip:ru"}},
		object{"type": "field", "outboundTag": "block", "domain": "keyword:ads"},
		object{"type": "field", "outboundTag": "direct", "domain": []string{"c.d"}, "port": "80"},
		object{"type": "field", "outboundTag": "proxy", "network": "tcp,udp"}), xrayServer(1081, "Второй")})
	d := readDocument(text)
	if len(d.Servers) != 2 || d.Servers[0].Name != "Полный" || d.Servers[0].Port != 1080 {
		t.Fatalf("%s", mustJSON(d))
	}
	rules := d.Servers[0].Rules
	if len(rules) != 3 || len(rules[0].Suffix) != 1 || len(rules[0].Sets) != 1 || len(rules[0].Domain) != 1 || len(rules[0].Regex) != 1 ||
		!rules[1].Private || len(rules[1].Sets) != 1 || rules[2].To != toBlock || len(rules[2].Keyword) != 1 {
		t.Errorf("rules: %s", mustJSON(rules))
	}
	if len(d.Servers[1].Rules) != 0 {
		t.Error("the rules of one server got to another")
	}
	if problem := checkServer(d.Servers[0]); problem != "" {
		t.Error(problem)
	}
}

// The forms that Xray has given up still come from providers.
func TestOldXraySettings(t *testing.T) {
	stream := object{"network": "tcp", "security": "reality", "realitySettings": object{"serverName": "b.com", "publicKey": realityKey, "shortId": "ab", "fingerprint": "chrome"}}
	for _, main := range []object{
		{"protocol": "vless", "settings": object{"vnext": []any{object{"address": "a.example.com", "port": 443, "users": []any{object{"id": id, "encryption": "none", "flow": "xtls-rprx-vision"}}}}}, "streamSettings": stream},
		{"protocol": "vmess", "settings": object{"vnext": []any{object{"address": "a.example.com", "port": 443, "users": []any{object{"id": id, "security": "auto"}}}}}, "mux": object{"enabled": true, "concurrency": 4}},
		{"protocol": "trojan", "settings": object{"servers": []any{object{"address": "a.example.com", "port": 443, "password": "p"}}}},
		{"protocol": "shadowsocks", "settings": object{"servers": []any{object{"address": "a.example.com", "port": 443, "password": "p", "method": "aes-256-gcm"}}}},
		{"protocol": "vless", "settings": object{"address": "a.example.com", "port": 443, "id": id, "encryption": "none"}, "proxySettings": object{"tag": "hop"}},
	} {
		main["tag"] = "proxy"
		hop := object{"tag": "hop", "protocol": "socks", "settings": object{"servers": []any{object{"address": "127.0.0.1", "port": 1080, "users": []any{object{"user": "u", "pass": "p"}}}}}}
		d := readDocument(mustJSON(object{"remarks": "x", "outbounds": []any{main, hop, object{"tag": "direct", "protocol": "freedom"}}}))
		if len(d.Servers) != 1 || d.Servers[0].Address != "a.example.com" || d.Servers[0].Port != 443 {
			t.Fatalf("%s", mustJSON(d))
		}
		if problem := checkServer(d.Servers[0]); problem != "" {
			t.Errorf("%v: %s", main["protocol"], problem)
		}
		if hasHop := strings.Contains(string(d.Servers[0].Xray), `"hop"`); hasHop != (main["proxySettings"] != nil) {
			t.Errorf("%v: %s", main["protocol"], d.Servers[0].Xray)
		}
	}
}

func TestHappRouting(t *testing.T) {
	body := object{"Name": "RU", "GlobalProxy": "false", "RouteOrder": "direct-block-proxy", "DirectSites": []string{"geosite:category-ru", "domain:x.ru", "word"},
		"DirectIp": []string{"geoip:private", "1.2.3.4"}, "ProxySites": "domain:y.com, full:z.com", "BlockSites": []string{"geosite:no-such-set-at-all"}}
	for _, text := range []string{"happ://routing/add/" + pack(body), pack(body), string(mustJSON(body))} {
		r, err := readRouting(text)
		if err != nil || !r.OnlySelected || len(r.Rules) != 2 {
			t.Fatalf("%v %s", err, mustJSON(r))
		}
		direct, proxy := r.Rules[0], r.Rules[1]
		if direct.To != toDirect || !direct.Private || len(direct.Sets) != 1 || len(direct.IP) != 1 || len(direct.Keyword) != 1 ||
			proxy.To != toProxy || len(proxy.Suffix) != 1 || len(proxy.Domain) != 1 {
			t.Errorf("%s", mustJSON(r))
		}
	}
	if r, err := readRouting("happ://routing/off"); r != nil || err != nil {
		t.Error("off means no rules")
	}
	if _, err := readRouting("happ://routing/add/%%%"); err == nil {
		t.Error("broken rules must not pass")
	}
}

func TestSites(t *testing.T) {
	for text, want := range map[string]string{
		"example.com": "domain_suffix:example.com", "https://www.Example.com/a?b": "domain_suffix:www.example.com", "*.example.com": "domain_suffix:example.com",
		"пример.рф": "domain_suffix:xn--e1afmkfd.xn--p1ai", "1.2.3.4": "ip_cidr:1.2.3.4", "10.1.2.3/8": "ip_cidr:10.0.0.0/8", "[2001:db8::1]": "ip_cidr:2001:db8::1",
		"example.com:8080": "domain_suffix:example.com", "": "", "localhost": "", "a b.com": "", "1.2.3.4/99": "", "0.0.0.0/0": "", "ftp://x.com": "", "300.1.1.1": "",
		"a..com": "", "user@example.com": "",
	} {
		got, err := ReadSite(text, false)
		if got != want || (err == nil) != (want != "") {
			t.Errorf("%q: %q, %v; want %q", text, got, err, want)
		}
	}
	if got, _ := ReadSite("example.com", true); got != "domain:example.com" {
		t.Error(got)
	}
}

func TestNotes(t *testing.T) {
	a := &answer{document: &document{}}
	notes := map[string]string{
		"profile-title": "base64:0J/RgNC+0LLQsNC50LTQtdGA", "subscription-userinfo": "upload=1; download=2; total=10737418240; expire=1893456000",
		"profile-update-interval": "12", "support-url": "https://t.me/x", "profile-web-page-url": "javascript:alert(1)",
	}
	a.readNotes(func(name string) string { return notes[name] })
	if a.Title != "Провайдер" || a.Up != 1 || a.Down != 2 || a.Total != 10737418240 || a.Expires != 1893456000 || a.Interval != 12 || a.Support == "" || a.Site != "" {
		text, _ := json.Marshal(a)
		t.Errorf("%s", text)
	}
}
