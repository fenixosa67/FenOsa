// FenOsa · 2026-12-24 · GPL-3.0

package mobile

import (
	"bytes"
	"encoding/json"
	"errors"
	"net"
	"regexp"
	"slices"
	"strconv"
	"strings"

	"github.com/ghodss/yaml"
)

// document is what an answer of a provider, a file or the clipboard comes to.
type document struct {
	Servers []*Server `json:"servers"`
	Skipped int       `json:"skipped"`
	Problem string    `json:"problem,omitempty"` // why the first one was skipped
	Routing *Routing  `json:"routing,omitempty"`
}

func (d *document) add(server *Server, err error) {
	switch {
	case err != nil:
		d.Skipped++
		if d.Problem == "" {
			d.Problem = err.Error()
		}
	case server != nil && isPlaceholder(server):
		d.Skipped++
		if d.Problem == "" {
			d.Problem = "Провайдер прислал заглушку вместо серверов: " + server.Name
		}
	case server != nil:
		d.Servers = append(d.Servers, server)
	}
}

// isPlaceholder knows the "servers" by which providers say something to the user, for instance that the app is not
// supported. Nobody can connect to them.
func isPlaceholder(server *Server) bool {
	return server.Address == "0.0.0.0" || server.Address == "127.0.0.1" && server.Port == 1
}

func readDocument(body []byte) *document {
	d := &document{}
	d.read(body, 0)
	return d
}

func (d *document) read(body []byte, depth int) {
	body = bytes.TrimSpace(bytes.TrimPrefix(body, []byte("\xef\xbb\xbf")))
	if len(body) == 0 || depth > 3 {
		return
	}
	switch {
	case body[0] == '{':
		d.readObject(body)
	case body[0] == '[' && !bytes.HasPrefix(body, []byte("[Interface]")):
		var items []json.RawMessage
		if err := json.Unmarshal(body, &items); err != nil {
			d.add(nil, errors.New("ответ провайдера повреждён"))
			return
		}
		for _, item := range items {
			d.readObject(item)
		}
	case bytes.HasPrefix(body, []byte("[Interface]")):
		d.add(readWireGuardFile(string(body)))
	case regexp.MustCompile(`(?m)^proxies\s*:`).Match(body):
		d.readClash(body)
	case bytes.Contains(body, []byte("://")):
		d.readLines(string(body))
	default:
		if decoded, ok := fromBase64(string(body)); ok {
			d.read(decoded, depth+1)
		}
	}
}

func (d *document) readLines(text string) {
	for _, line := range strings.Split(text, "\n") {
		line = strings.TrimSpace(line)
		if line == "" || strings.HasPrefix(line, "#") || strings.HasPrefix(line, "//") || strings.HasPrefix(line, ";") {
			continue
		}
		if strings.Contains(strings.ToLower(line), "://routing/") {
			if routing, err := readRouting(line); err == nil && routing != nil {
				d.Routing = routing
			}
			continue
		}
		// Our own links and those of programs that share them pack an outbound of sing-box.
		if _, packed, found := strings.Cut(line, "://add/"); found {
			if data, ok := fromBase64(packed); ok {
				d.readObject(data)
				continue
			}
		}
		if !strings.Contains(line, "://") {
			continue
		}
		d.add(readLink(line))
	}
}

func (d *document) readObject(data []byte) {
	var head struct {
		Type      string            `json:"type"`
		Protocol  string            `json:"protocol"`
		Outbounds []json.RawMessage `json:"outbounds"`
		Endpoints []json.RawMessage `json:"endpoints"`
		Servers   []json.RawMessage `json:"servers"`
	}
	if err := json.Unmarshal(data, &head); err != nil {
		d.add(nil, errors.New("ответ провайдера повреждён"))
		return
	}
	switch {
	case head.Type != "" && head.Outbounds == nil:
		d.addSingBox(data)
	case head.Protocol != "":
		d.addXray(data)
	case len(head.Outbounds)+len(head.Endpoints) > 0:
		var first struct {
			Protocol string `json:"protocol"`
		}
		if len(head.Outbounds) > 0 {
			_ = json.Unmarshal(head.Outbounds[0], &first)
		}
		if first.Protocol != "" {
			d.addXray(data)
			return
		}
		for _, item := range append(head.Outbounds, head.Endpoints...) {
			d.addSingBox(item)
		}
	case len(head.Servers) > 0:
		for _, item := range head.Servers {
			d.addSIP008(item)
		}
	default:
		d.add(nil, errors.New("в ответе провайдера нет серверов"))
	}
}

func (d *document) addSIP008(data []byte) {
	var s struct {
		Remarks    string   `json:"remarks"`
		Server     string   `json:"server"`
		Port       flexible `json:"server_port"`
		Password   string   `json:"password"`
		Method     string   `json:"method"`
		Plugin     string   `json:"plugin"`
		PluginOpts string   `json:"plugin_opts"`
	}
	if json.Unmarshal(data, &s) != nil || s.Server == "" {
		d.add(nil, errors.New("ответ провайдера повреждён"))
		return
	}
	if s.Plugin != "" && s.PluginOpts != "" {
		s.Plugin += ";" + s.PluginOpts
	}
	d.add(newShadowsocks(s.Remarks, s.Server, s.Port.number(), s.Method, s.Password, s.Plugin))
}

// ---- sing-box

var singNames = map[string]string{
	"vless": "VLESS", "vmess": "VMess", "trojan": "Trojan", "shadowsocks": "Shadowsocks", "hysteria2": "Hysteria2",
	"hysteria": "Hysteria", "tuic": "TUIC", "anytls": "AnyTLS", "socks": "SOCKS", "http": "HTTP", "wireguard": "WireGuard",
	"shadowtls": "ShadowTLS", "ssh": "SSH", "snell": "Snell", "mieru": "Mieru",
}

func (d *document) addSingBox(data []byte) {
	var outbound map[string]any
	if json.Unmarshal(data, &outbound) != nil {
		d.add(nil, errors.New("ответ провайдера повреждён"))
		return
	}
	kind, _ := outbound["type"].(string)
	name, known := singNames[kind]
	if !known {
		switch kind {
		case "direct", "block", "dns", "selector", "urltest", "":
		default:
			d.add(nil, errors.New("тип сервера «"+kind+"» не поддерживается"))
		}
		return
	}
	if outbound["detour"] != nil {
		d.add(nil, errors.New("цепочки серверов не поддерживаются"))
		return
	}
	server := &Server{Type: name}
	server.Name, _ = outbound["tag"].(string)
	delete(outbound, "tag")
	server.Address, _ = outbound["server"].(string)
	server.Port = numberOf(outbound["server_port"])
	if kind == "wireguard" {
		if outbound["peers"] == nil { // the form before endpoints
			server, err := newWireGuard(server.Name, server.Address, server.Port, wireGuard{
				privateKey: textOf(outbound["private_key"]), publicKey: textOf(outbound["peer_public_key"]),
				preshared: textOf(outbound["pre_shared_key"]), addresses: textsOf(outbound["local_address"]),
				reserved: textsOf(outbound["reserved"]), mtu: numberOf(outbound["mtu"]),
			})
			d.add(server, err)
			return
		}
		if peers, _ := outbound["peers"].([]any); len(peers) > 0 {
			peer, _ := peers[0].(map[string]any)
			server.Address, server.Port = textOf(peer["address"]), numberOf(peer["port"])
		}
		server.Endpoint = mustJSON(outbound)
	} else {
		server.setOutbound(outbound)
	}
	if server.Name == "" {
		server.Name = net.JoinHostPort(server.Address, strconv.Itoa(server.Port))
	}
	d.add(server, nil)
}

func numberOf(value any) int {
	switch value := value.(type) {
	case float64:
		return int(value)
	case string:
		number, _ := strconv.Atoi(strings.TrimSpace(value))
		return number
	}
	return 0
}

func textOf(value any) string {
	switch value := value.(type) {
	case string:
		return value
	case float64:
		return strconv.FormatFloat(value, 'f', -1, 64)
	case bool:
		return strconv.FormatBool(value)
	}
	return ""
}

func textsOf(value any) []string {
	items, ok := value.([]any)
	if !ok {
		return list(textOf(value))
	}
	var texts []string
	for _, item := range items {
		texts = append(texts, textOf(item))
	}
	return texts
}

// ---- Xray

var xrayNames = map[string]string{
	"vless": "VLESS", "vmess": "VMess", "trojan": "Trojan", "shadowsocks": "Shadowsocks", "socks": "SOCKS", "http": "HTTP",
	"wireguard": "WireGuard", "hysteria": "Hysteria2",
}

// addXray takes a whole configuration, or one outbound. The outbounds stay as the provider wrote them: Xray itself runs
// them, so nothing gets lost.
func (d *document) addXray(data []byte) {
	var config struct {
		Protocol  string            `json:"protocol"`
		Remarks   string            `json:"remarks"`
		Outbounds []json.RawMessage `json:"outbounds"`
		Routing   struct {
			Rules     []map[string]json.RawMessage `json:"rules"`
			Balancers []json.RawMessage            `json:"balancers"`
		} `json:"routing"`
		Observatory      json.RawMessage `json:"observatory"`
		BurstObservatory json.RawMessage `json:"burstObservatory"`
	}
	if json.Unmarshal(data, &config) != nil {
		d.add(nil, errors.New("ответ провайдера повреждён"))
		return
	}
	if config.Protocol != "" {
		config.Outbounds = []json.RawMessage{data}
	}
	var outbounds []map[string]any
	actions := make(map[string]string)
	stages := make(map[string]bool) // what a loopback calls the traffic that it sends through the rules once more
	first := -1
	for _, item := range config.Outbounds {
		var outbound map[string]any
		if json.Unmarshal(item, &outbound) != nil {
			continue
		}
		tag := textOf(outbound["tag"])
		switch protocol := textOf(outbound["protocol"]); protocol {
		case "freedom":
			actions[tag] = toDirect
		case "blackhole":
			actions[tag] = toBlock
		case "loopback":
			stages[textOf(dig(outbound, "settings", "inboundTag"))] = true
		case "dns":
		default:
			if xrayNames[protocol] == "" {
				d.add(nil, errors.New("тип сервера «"+protocol+"» не поддерживается"))
				return
			}
			actions[tag] = toProxy
			if first < 0 || tag == "proxy" && textOf(outbounds[first]["tag"]) != "proxy" {
				first = len(outbounds)
			}
		}
		outbounds = append(outbounds, outbound)
	}
	if first < 0 {
		d.add(nil, errors.New("в настройке провайдера нет сервера"))
		return
	}
	outbounds[0], outbounds[first] = outbounds[first], outbounds[0]
	main := outbounds[0]
	server := &Server{Name: strings.TrimSpace(config.Remarks), Type: xrayNames[textOf(main["protocol"])], JSON: true}
	server.Address, server.Port = xrayAddress(main)
	if server.Name == "" {
		server.Name = textOf(main["tag"])
	}
	balancer := ""
	inner := []any{}
	for _, item := range config.Routing.Rules {
		if isInner(item, stages) {
			if rule := withoutGeo(item); rule != nil {
				inner = append(inner, rule)
			}
			continue
		}
		if tag := text(item["balancerTag"]); tag != "" {
			balancer = tag // the last one is for all the rest
			continue
		}
		if rule, ok := xrayRule(item, actions); ok {
			server.Rules = append(server.Rules, rule)
		}
	}
	if balancer != "" && len(config.Routing.Balancers) > 0 {
		full := object{"outbounds": outbounds, "routing": object{
			"balancers": config.Routing.Balancers,
			"rules":     append(inner, object{"type": "field", "network": "tcp,udp", "balancerTag": balancer}),
		}}
		if config.Observatory != nil {
			full["observatory"] = config.Observatory
		}
		if config.BurstObservatory != nil {
			full["burstObservatory"] = config.BurstObservatory
		}
		server.Xray = mustJSON(full)
	} else {
		server.Xray = mustJSON(neededOutbounds(outbounds))
	}
	d.add(server, nil)
}

// isInner tells whether a rule is only about traffic that has come through a loopback: "of these servers first, or else of those". Such rules
// stay inside Xray. Without them the traffic would get to the loopback again and again.
func isInner(rule map[string]json.RawMessage, stages map[string]bool) bool {
	var tags any
	_ = json.Unmarshal(rule["inboundTag"], &tags)
	from := textsOf(tags)
	return len(from) > 0 && !slices.ContainsFunc(from, func(tag string) bool { return !stages[tag] })
}

// withoutGeo leaves out the lists of a file that phones do not have: Xray would not start. A rule about nothing else is left out as a whole.
func withoutGeo(rule map[string]json.RawMessage) map[string]json.RawMessage {
	for _, key := range []string{"domain", "ip", "source", "sourceIP", "localIP"} {
		if rule[key] == nil {
			continue
		}
		var value any
		_ = json.Unmarshal(rule[key], &value)
		left := slices.DeleteFunc(textsOf(value), func(entry string) bool {
			return slices.Contains([]string{"geosite", "geoip", "ext", "ext-domain", "ext-ip"}, kindOf(entry))
		})
		if len(left) == 0 {
			return nil
		}
		rule[key] = mustJSON(left)
	}
	return rule
}

// kindOf is "domain" in "domain:example.com".
func kindOf(entry string) string {
	kind, _, _ := strings.Cut(entry, ":")
	return kind
}

func text(value json.RawMessage) string {
	var text string
	_ = json.Unmarshal(value, &text)
	return text
}

// neededOutbounds keeps the first one and those that it dials through.
func neededOutbounds(outbounds []map[string]any) []map[string]any {
	byTag := make(map[string]map[string]any)
	for _, outbound := range outbounds {
		if tag := textOf(outbound["tag"]); tag != "" {
			byTag[tag] = outbound
		}
	}
	needed := outbounds[:1:1]
	seen := map[string]bool{textOf(outbounds[0]["tag"]): true}
	for i := 0; i < len(needed); i++ {
		for _, tag := range []string{
			textOf(dig(needed[i], "proxySettings", "tag")),
			textOf(dig(needed[i], "streamSettings", "sockopt", "dialerProxy")),
		} {
			if next := byTag[tag]; tag != "" && next != nil && !seen[tag] {
				seen[tag] = true
				needed = append(needed, next)
			}
		}
	}
	return needed
}

func dig(value any, keys ...string) any {
	for _, key := range keys {
		next, _ := value.(map[string]any)
		value = next[key]
	}
	return value
}

func xrayAddress(outbound map[string]any) (string, int) {
	settings, _ := outbound["settings"].(map[string]any)
	for _, key := range []string{"vnext", "servers", "peers"} {
		if items, _ := settings[key].([]any); len(items) > 0 {
			first, _ := items[0].(map[string]any)
			if endpoint := textOf(first["endpoint"]); endpoint != "" {
				host, port, _ := net.SplitHostPort(endpoint)
				return host, numberOf(port)
			}
			return textOf(first["address"]), numberOf(first["port"])
		}
	}
	return textOf(settings["address"]), numberOf(settings["port"])
}

// xrayRule reads a rule that asks for sites or for addresses and for nothing else. One that also asks for a port or a
// protocol holds for less than the list would.
func xrayRule(item map[string]json.RawMessage, actions map[string]string) (Rule, bool) {
	rule := Rule{To: actions[text(item["outboundTag"])]}
	if rule.To == "" {
		return rule, false
	}
	for key := range item {
		switch key {
		case "type", "outboundTag", "ruleTag", "domain", "ip", "domainMatcher":
		default:
			return rule, false
		}
	}
	if item["domain"] != nil && item["ip"] != nil {
		return rule, false
	}
	for _, entry := range entriesOf(item["domain"], false) {
		rule.add(entry, false)
	}
	for _, entry := range entriesOf(item["ip"], false) {
		rule.add(entry, true)
	}
	return rule, !rule.isEmpty()
}

// ---- WireGuard file

func readWireGuardFile(text string) (*Server, error) {
	values := make(map[string]string)
	section := ""
	for _, line := range strings.Split(text, "\n") {
		line = strings.TrimSpace(line)
		if strings.HasPrefix(line, "[") {
			section = strings.ToLower(strings.Trim(line, "[]"))
			continue
		}
		key, value, found := strings.Cut(line, "=")
		if !found || strings.HasPrefix(line, "#") {
			continue
		}
		key = section + "." + strings.ToLower(strings.TrimSpace(key))
		if values[key] == "" {
			values[key] = strings.TrimSpace(value)
		}
	}
	for _, key := range []string{"interface.jc", "interface.s1", "interface.h1"} {
		if values[key] != "" {
			return nil, errors.New("AmneziaWG пока не поддерживается на Android")
		}
	}
	l := &link{}
	if err := l.setHostPort(values["peer.endpoint"]); err != nil {
		return nil, err
	}
	return newWireGuard("WireGuard "+l.host, l.host, l.port, wireGuard{
		privateKey: values["interface.privatekey"], publicKey: values["peer.publickey"], preshared: values["peer.presharedkey"],
		addresses: list(values["interface.address"]), mtu: flexible(values["interface.mtu"]).number(),
		keepalive: flexible(values["peer.persistentkeepalive"]).number(),
	})
}

// ---- Clash

func (d *document) readClash(body []byte) {
	data, err := yaml.YAMLToJSON(body)
	if err != nil {
		d.add(nil, errors.New("ответ провайдера повреждён"))
		return
	}
	var config struct {
		Proxies []map[string]any `json:"proxies"`
	}
	if json.Unmarshal(data, &config) != nil {
		d.add(nil, errors.New("ответ провайдера повреждён"))
		return
	}
	for _, proxy := range config.Proxies {
		d.add(clashServer(proxy))
	}
}

func clashServer(p map[string]any) (*Server, error) {
	get := func(keys ...string) string {
		for _, key := range keys {
			if value := textOf(p[key]); value != "" {
				return value
			}
		}
		return ""
	}
	name, host, port := get("name"), get("server"), numberOf(p["port"])
	s := stream{
		network: get("network"), sni: get("servername", "sni"), alpn: textsOf(p["alpn"]), fingerprint: get("client-fingerprint"),
		insecure: get("skip-cert-verify") == "true",
	}
	if get("tls") == "true" {
		s.security = "tls"
	}
	if key := textOf(dig(p["reality-opts"], "public-key")); key != "" {
		s.security, s.publicKey, s.shortID = "reality", key, textOf(dig(p["reality-opts"], "short-id"))
	}
	switch s.network {
	case "ws":
		s.path = textOf(dig(p["ws-opts"], "path"))
		s.host = textOf(dig(p["ws-opts"], "headers", "Host"))
		if textOf(dig(p["ws-opts"], "v2ray-http-upgrade")) == "true" {
			s.network = "httpupgrade"
		}
	case "grpc":
		s.service = textOf(dig(p["grpc-opts"], "grpc-service-name"))
	case "h2":
		s.path, s.host = textOf(dig(p["h2-opts"], "path")), strings.Join(textsOf(dig(p["h2-opts"], "host")), ",")
	case "http":
		s.network, s.headerHTTP = "tcp", true
		s.path = strings.Join(textsOf(dig(p["http-opts"], "path")), ",")
		s.host = strings.Join(textsOf(dig(p["http-opts"], "headers", "Host")), ",")
	case "xhttp":
		s.path, s.host, s.mode = textOf(dig(p["xhttp-opts"], "path")), textOf(dig(p["xhttp-opts"], "host")), textOf(dig(p["xhttp-opts"], "mode"))
	}
	s.normalize()
	quic := func(alpn ...string) object {
		l := &link{host: host, query: map[string]string{"sni": get("sni", "servername"), "insecure": get("skip-cert-verify"), "alpn": strings.Join(s.alpn, ",")}}
		return quicTLS(l, alpn...)
	}
	server := &Server{Name: name, Address: host, Port: port}
	switch kind := get("type"); kind {
	case "vless":
		return newVless(name, host, port, get("uuid"), get("flow"), get("encryption"), get("packet-encoding"), s)
	case "vmess":
		return newVmess(name, host, port, get("uuid"), get("cipher"), numberOf(p["alterId"]), s)
	case "trojan":
		if s.security == "" {
			s.security = "tls"
		}
		return newTrojan(name, host, port, get("password"), s)
	case "ss":
		plugin := ""
		switch get("plugin") {
		case "obfs":
			plugin = "obfs-local;obfs=" + textOf(dig(p["plugin-opts"], "mode")) + ";obfs-host=" + textOf(dig(p["plugin-opts"], "host"))
		case "":
		default:
			plugin = get("plugin")
		}
		return newShadowsocks(name, host, port, get("cipher"), get("password"), plugin)
	case "hysteria2":
		server.Type = "Hysteria2"
		outbound := object{"type": "hysteria2", "server": host, "server_port": port, "password": get("password", "auth"), "tls": quic("h3")}
		if hops := portHops(get("ports")); len(hops) > 0 {
			outbound["server_ports"] = hops
		}
		if obfs := get("obfs"); obfs != "" {
			outbound["obfs"] = object{"type": obfs, "password": get("obfs-password")}
		}
		return server.setOutbound(outbound), nil
	case "tuic":
		server.Type = "TUIC"
		outbound := object{"type": "tuic", "server": host, "server_port": port, "uuid": get("uuid"), "password": get("password"), "tls": quic("h3")}
		if control := get("congestion-controller"); control != "" {
			outbound["congestion_control"] = control
		}
		return server.setOutbound(outbound), nil
	case "anytls":
		server.Type = "AnyTLS"
		s.security = "tls"
		return server.setOutbound(object{"type": "anytls", "server": host, "server_port": port, "password": get("password"), "tls": s.singTLS(host)}), nil
	case "socks5", "http":
		server.Type = map[string]string{"socks5": "SOCKS", "http": "HTTP"}[kind]
		outbound := object{"type": strings.TrimSuffix(kind, "5"), "server": host, "server_port": port}
		if user := get("username"); user != "" {
			outbound["username"], outbound["password"] = user, get("password")
		}
		if kind == "http" && s.security != "" {
			outbound["tls"] = s.singTLS(host)
		}
		return server.setOutbound(outbound), nil
	case "wireguard":
		addresses := append(textsOf(p["ip"]), textsOf(p["ipv6"])...)
		return newWireGuard(name, host, port, wireGuard{privateKey: get("private-key"), publicKey: get("public-key"),
			preshared: get("pre-shared-key"), addresses: addresses, reserved: textsOf(p["reserved"]), mtu: numberOf(p["mtu"]),
			keepalive: numberOf(p["persistent-keepalive"])})
	default:
		return nil, errors.New("тип сервера «" + kind + "» не поддерживается")
	}
}
